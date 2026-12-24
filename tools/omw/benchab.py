"""`omw [flavour] bench --ab=<switch>[=<a>,<b>] [--legs=N] [bench args]`: one harness switch's timing A/B on
`bench`. A throwaway leg first, which compiles what a shader change made new and brings the card to its clock;
then N legs of each side in turn, a then b, so what the card drifts by over the run falls on both alike. Each
zone and each of the host's rows, by its median and its p99 over the legs, beside the spread of the legs' own
medians: a difference the spread does not exceed is no difference. Every leg keeps its record and its log, under
`--out` or the build's `bench-ab`, which the next A/B replaces.

**A leg that ran under another premise ends the run** (`refuse_unlike`), as each record is read: the table is one
switch's difference only while nothing else differs."""

import statistics
import sys
from dataclasses import dataclass
from pathlib import Path

from omw.build import Build
from omw.exitstatus import ExitStatus, worst
from omw.noise import Side, sides_of
from omw.record import VERSION, Record, read_record
from omw.system import Refusal, Switches, fresh_folder, named_path, read_text

# How many legs a side runs where the line names none: enough that the median of their medians is not one
# leg's luck, few enough that the run stays minutes.
DEFAULT_LEGS = 5

# What a record's header says of the heap on huge pages, as a share. **Compared as whether any stood**: the share
# moves leg to leg with what the system could give, and a frame's time follows whether its tables stood on them.
HUGE_PAGE_SHARE = "hugePageShare"
HUGE_PAGES = "huge pages"

# The header's own list of the premises no switch is about (`RtxTool::PremiseScope::Run`): the build, the card, the
# session, the content. The rest of a header is the switch's to change.
SHARED = "shared"


@dataclass(frozen=True)
class Plan:
    sides: tuple[Side, Side]
    legs: int
    out: Path | None
    rest: tuple[str, ...]


@dataclass(frozen=True)
class Row:
    """One zone or host row of one place over a side's legs: the median of the legs' medians and of their p99s,
    and how far the legs' medians spread."""
    median: float
    p99: float
    spread: float


def plan(args: list[str]) -> Plan:
    switches = Switches("bench", "one switch's timing A/B on `bench`; the rest of the line goes to every leg")
    switches.add_argument("--ab", required=True, help="the switch, or `<switch>=<a>,<b>` for two values")
    switches.add_argument("--legs", type=int, default=DEFAULT_LEGS, help="how many legs each side runs")
    switches.add_argument("--out", type=named_path, help="where the legs go, the build's `bench-ab` if not given")
    asked, rest = switches.parse_known_args(args)
    if asked.legs < 2:
        raise Refusal(f"--legs={asked.legs} gives no spread to read a difference against: two or more")
    if any(arg == "--json" or arg.startswith("--json=") for arg in rest):
        raise Refusal("--json is the A/B's own, a record a leg")
    return Plan(sides_of(asked.ab), asked.legs, asked.out, tuple(rest))


def premise(header: dict) -> dict:
    """What a leg ran under, as two legs are compared by it: its record's header, the huge pages as whether any
    stood, which a system that does not say answers with none."""
    told = {key: value for key, value in header.items() if key != HUGE_PAGE_SHARE}
    told[HUGE_PAGES] = float(header.get(HUGE_PAGE_SHARE) or 0.0) > 0.0
    told[SHARED] = [HUGE_PAGES if key == HUGE_PAGE_SHARE else key for key in header[SHARED]]
    return told


def refuse_unlike(sides: tuple[Side, Side], headers: tuple[list[dict], list[dict]]) -> None:
    """Raises `Refusal`, naming the premise, where two legs of one side ran under headers that differ in anything
    (`premise`), or the two sides differ in what no switch is about (`SHARED`). A side's legs are held
    against its first, and the sides by their firsts, so every pair is covered once each side agrees with itself."""
    premises = tuple([premise(header) for header in legs] for legs in headers)
    for side, legs in zip(sides, premises, strict=True):
        for index, leg in enumerate(legs[1:], start=2):
            for key in sorted(leg.keys() | legs[0].keys()):
                if leg.get(key) != legs[0].get(key):
                    raise Refusal(f"{side.label}-{index} ran under another `{key}` than {side.label}-1, "
                                  f"{leg.get(key)!r} against {legs[0].get(key)!r}: a side's legs measure one thing")
    if not premises[0] or not premises[1]:
        return
    a, b = sides
    for key in premises[0][0][SHARED]:
        first, second = premises[0][0].get(key), premises[1][0].get(key)
        if first != second:
            raise Refusal(f"{a.label} and {b.label} ran under different `{key}`, {first!r} against {second!r}: "
                          f"the difference between them would not be the switch's")


def read_rows(record: Record) -> dict[str, dict[str, tuple[float, float]]]:
    """Each place's zones and host rows in one leg's record (`omw.record`): by place, then by row, the
    median and the p99. A zone is named as the report names it, a host row with its `Ms` dropped and `cpu `
    before it."""
    places: dict[str, dict[str, tuple[float, float]]] = {}
    for place in record.places:
        rows: dict[str, tuple[float, float]] = {}
        for key, value in place.items():
            if key.endswith("Ms") and isinstance(value, dict) and "median" in value:
                rows["cpu " + key.removesuffix("Ms")] = (float(value["median"]), float(value["p99"]))
        for zone, value in place.get("gpuMs", {}).items():
            rows[zone] = (float(value["times"]["median"]), float(value["times"]["p99"]))
        places[place["view"]] = rows
    return places


def gather(legs: list[dict[str, dict[str, tuple[float, float]]]]) -> dict[str, dict[str, Row]]:
    """A side's legs, row by row: a row met on fewer legs than all is left out, as no median of it is whole. **The
    lower median**, a figure some leg measured: between an even count's middle two, the mean is a time no leg ran
    at."""
    gathered: dict[str, dict[str, Row]] = {}
    for place in legs[0]:
        rows: dict[str, Row] = {}
        for name in legs[0][place]:
            figures = [leg[place][name] for leg in legs if place in leg and name in leg[place]]
            if len(figures) != len(legs):
                continue
            medians = [median for median, _ in figures]
            rows[name] = Row(statistics.median_low(medians), statistics.median_low(p99 for _, p99 in figures),
                             max(medians) - min(medians))
        gathered[place] = rows
    return gathered


def table(sides: tuple[Side, Side], first: dict[str, dict[str, Row]], second: dict[str, dict[str, Row]]) -> str:
    """Each place's rows, the costliest first by the first side, each side's median, p99 and spread, and the
    median's change; a change no larger than either side's spread is marked as within it."""
    a, b = sides
    lines = [f"{a.switch} against {b.switch}, ms"]
    for place, rows in first.items():
        other = second.get(place, {})
        lines.append(f"  {place}")
        lines.append(f"    {'':<20} {a.label + ' median':>14} {b.label + ' median':>14} {'change':>8} "
                     f"{'spreads':>15} {a.label + ' p99':>11} {b.label + ' p99':>11}")
        for name in sorted(rows, key=lambda row: -rows[row].median):
            x, y = rows[name], other.get(name)
            if y is None:
                lines.append(f"    {name:<20} measured on one side only")
                continue
            change = y.median - x.median
            within = abs(change) <= max(x.spread, y.spread)
            lines.append(f"    {name:<20} {x.median:>14.3f} {y.median:>14.3f} {change:>+8.3f} "
                         f"{x.spread:>7.3f} {y.spread:>7.3f} {x.p99:>11.3f} {y.p99:>11.3f}"
                         f"{'  within the spread' if within else ''}")
    return "\n".join(lines)


def ab(build: Build, args: list[str]) -> int:
    asked = plan(args)
    build.build_harness()
    out = asked.out or fresh_folder(build.dir / "bench-ab")
    out.mkdir(parents=True, exist_ok=True)

    def leg(side: Side, name: str, record: Path | None) -> int:
        log = out / f"{name}.log"
        print(f"bench: {name}, {side.switch}", flush=True)
        json_switch = [f"--json={record}"] if record else []
        with log.open("w", encoding="utf-8") as written:
            ended = build.harness("bench", side.switch, *json_switch, *asked.rest, stdout=written, stderr=written)
        if ended.returncode != 0 or (record is not None and not record.is_file()):
            print(f"the leg failed with status {ended.returncode}, see {log}", file=sys.stderr)
            # A failure at the least: a leg that differed, or passed and wrote no record, is no leg of an A/B.
            return worst([ended.returncode, ExitStatus.FAILED])
        return ExitStatus.PASSED

    if (failed := leg(asked.sides[0], "warmup", None)) != ExitStatus.PASSED:
        return failed
    read: tuple[list, list] = ([], [])
    headers: tuple[list[dict], list[dict]] = ([], [])
    for index in range(1, asked.legs + 1):
        for at, side in enumerate(asked.sides):
            record = out / f"{side.label}-{index}.jsonl"
            if (failed := leg(side, f"{side.label}-{index}", record)) != ExitStatus.PASSED:
                return failed
            written = read_record(read_text(record))
            if written.header.get("record") != VERSION:
                raise Refusal(f"{record} is a record of version {written.header.get('record', 1)}, and this reads "
                              f"version {VERSION}: the harness is another build's")
            headers[at].append(written.header)
            refuse_unlike(asked.sides, headers)
            read[at].append(read_rows(written))

    print(table(asked.sides, gather(read[0]), gather(read[1])))
    print(f"\nthe legs are in {out}")
    return ExitStatus.PASSED
