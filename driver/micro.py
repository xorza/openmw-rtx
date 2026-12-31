"""`omw release micro <bench> [--filter=<regex>] [--runs=N] [--out=<file>] [--against=<file>]`: a Google Benchmark
binary of the tree, `openmw_<bench>_benchmark`, built and run: each bench N times, the runs of all of them in random
order, so what the machine drifts by falls on all alike. Each by the median of its runs, beside how far they spread;
`--out` keeps the figures, and `--against` holds the run to those an earlier one kept.

**A bench's label is what it was given and what it made of it**, a digest each, where it has one. Two runs given
different inputs are refused, as their times are of different work; a different output is told in the line that tells
the time, and in the status."""

import json
import statistics
import subprocess
import sys
import tempfile
from dataclasses import asdict, dataclass
from pathlib import Path

from driver.build import Build
from driver.exitstatus import ExitStatus
from driver.system import Refusal, Switches, named_path, read_text

DEFAULT_RUNS = 7

# How long one run of a bench goes on. The runs of all of them take turns, so a bench is seen over the whole of the
# time the binary runs, and not in one stretch of it.
RUN_SECONDS = 0.1

# To microseconds, from each unit Google Benchmark reports in.
_UNITS = {"ns": 1e-3, "us": 1.0, "ms": 1e3, "s": 1e6}

# The counter a bench's time is divided by: how many of what it measures one iteration does.
_PER = "per"


@dataclass(frozen=True)
class Figure:
    """One bench: microseconds for one of what it measures, and the digests of its label, empty where it has none."""
    median: float
    spread: float
    given: str = ""
    made: str = ""


def figures(report: dict) -> dict[str, Figure]:
    """Each bench of a Google Benchmark JSON report, in the order of their names, as the runs' own is random. The
    spread is from the least run to the most."""
    times: dict[str, list[float]] = {}
    labels: dict[str, str] = {}
    for run in report["benchmarks"]:
        name = run["run_name"]
        if run.get("error_occurred"):
            raise Refusal(f"{name} failed: {run.get('error_message', '')}")
        if run["run_type"] != "iteration":
            continue
        times.setdefault(name, []).append(run["real_time"] * _UNITS[run["time_unit"]] / run.get(_PER, 1.0))
        labels[name] = run.get("label", "")
    found = {}
    for name, runs in sorted(times.items()):
        given, _, made = labels[name].partition(" ")
        found[name] = Figure(statistics.median(runs), max(runs) - min(runs), given, made)
    return found


def refuse_unlike(before: dict[str, Figure], after: dict[str, Figure]) -> None:
    for name in before.keys() & after.keys():
        if before[name].given != after[name].given:
            raise Refusal(f"{name} was given another input than the run it is held against, so their times are of "
                          "different work: name the same tiles or pictures for both")
    if not before.keys() & after.keys():
        raise Refusal("no bench is in both runs")


def _time(microseconds: float) -> str:
    return f"{microseconds / 1000:.3f} ms" if microseconds >= 1000 else f"{microseconds:.3f} us"


def table(after: dict[str, Figure], before: dict[str, Figure] | None = None) -> str:
    """A line a bench. Against an earlier run: its median, this one's and the change, marked where it is no larger than
    either's spread, and whether the output is the same."""
    width = max((len(name) for name in after), default=0)
    lines = []
    for name, now in after.items():
        spread = f"spread {now.spread / now.median:6.1%}"
        was = (before or {}).get(name)
        if was is None:
            lines.append(f"{name:<{width}}  {_time(now.median):>12}  {spread}" + ("  new" if before else ""))
            continue
        change = now.median - was.median
        notes = ["  within the spread"] if abs(change) <= max(now.spread, was.spread) else []
        if now.made:
            notes.append("  output the same" if now.made == was.made else "  OUTPUT MOVED")
        lines.append(f"{name:<{width}}  {_time(was.median):>12} -> {_time(now.median):>12}  "
                     f"{change / was.median:+7.1%}  {spread}{''.join(notes)}")
    lines += [f"{name:<{width}}  is not in this run" for name in before or {} if name not in after]
    return "\n".join(lines)


def moved(before: dict[str, Figure], after: dict[str, Figure]) -> bool:
    return any(before[name].made != after[name].made for name in before.keys() & after.keys())


def load(path: Path) -> dict[str, Figure]:
    try:
        return {name: Figure(**figure) for name, figure in json.loads(read_text(path)).items()}
    except (OSError, ValueError, TypeError, AttributeError) as error:
        raise Refusal(f"{path} holds no run `micro --out` kept: {error}") from error


def micro(build: Build, args: list[str]) -> int:
    switches = Switches("micro", "one bench binary, built, run and held against an earlier run")
    switches.add_argument("bench", help="`nav` for openmw_nav_benchmark")
    switches.add_argument("--filter", default="", help="a regex of the benches to run, all if not given")
    switches.add_argument("--runs", type=int, default=DEFAULT_RUNS, help="how often each bench runs")
    switches.add_argument("--out", type=named_path, help="the file to keep the figures in")
    switches.add_argument("--against", type=named_path, help="a file an earlier run kept")
    asked = switches.parse_args(args)
    if asked.runs < 2:
        raise Refusal(f"--runs={asked.runs} gives no spread to read a difference against: two or more")
    # Read first: a run takes a minute.
    before = load(asked.against) if asked.against else None

    binaries = {target.removeprefix("openmw_").removesuffix("_benchmark"): target
                for target in build.test_targets() if target.endswith("_benchmark")}
    if asked.bench not in binaries:
        raise Refusal(f"no bench is called {asked.bench!r}: {', '.join(sorted(binaries))}")
    target = binaries[asked.bench]
    build.build([target])

    with tempfile.TemporaryDirectory() as folder:
        # From the folder the line was typed in, as a bench's own variables name files from there.
        report = Path(folder) / "report.json"
        run = build.run_here([build.binary(target), f"--benchmark_filter={asked.filter or '.'}",
                              f"--benchmark_repetitions={asked.runs}", f"--benchmark_min_time={RUN_SECONDS}s",
                              "--benchmark_enable_random_interleaving=true", f"--benchmark_out={report}",
                              "--benchmark_out_format=json"], cwd=Path.cwd(), stdout=subprocess.DEVNULL)
        if run.returncode != 0:
            print(f"micro: {target} exited with {run.returncode}", file=sys.stderr)
            return ExitStatus.FAILED
        after = figures(json.loads(read_text(report)))
    if not after:
        raise Refusal(f"--filter={asked.filter} matches no bench of {target}")

    if asked.out:
        asked.out.write_text(json.dumps({name: asdict(figure) for name, figure in after.items()}, indent=1) + "\n",
                             encoding="utf-8")
    if before is not None:
        refuse_unlike(before, after)
    print(table(after, before))
    return ExitStatus.DIFFERED if before is not None and moved(before, after) else ExitStatus.PASSED
