"""`omw record <record> [--against=<record>]`: what a harness run's record (`driver.record`) says of memory, of what
crossed to the device and of storage, a place a line and the run under them. Against another record, each figure's
difference from that record's place of the same name, this one less that one. A record of `nav`'s is
`driver.navtable`'s."""

import enum
from collections.abc import Callable
from dataclasses import dataclass
from pathlib import Path
from typing import cast

from driver import navtable
from driver.record import VERSION, Record, read_record
from driver.system import Refusal, Switches, named_path, read_text

MIB = float(1 << 20)


class Kind(enum.Enum):
    """What a figure is of a place, which is what the run's line makes of it: a level that stood at the place's end,
    whose run is its most, or what the place spent, its loading with its frames, whose run is the sum."""
    HELD = enum.auto()
    SPENT = enum.auto()


@dataclass(frozen=True)
class Figure:
    name: str
    kind: Kind
    read: Callable[[dict], float | None]
    digits: int = 1


def _at(place: dict, *path: str) -> float | None:
    """The number at `path` in a place, or nothing where the system that wrote it said none: a null anywhere on the
    way."""
    found: object = place
    for key in path:
        if not isinstance(found, dict) or found.get(key) is None:
            return None
        found = found[key]
    return float(cast(float, found))


def _mib(*paths: tuple[str, ...]) -> Callable[[dict], float | None]:
    """The sum in MiB of the bytes at `paths`, or nothing where the place states none of them: a path a system
    leaves null beside one it states, as the two meanings of memory kept elsewhere, counts nothing."""
    def read(place: dict) -> float | None:
        stated = [value for value in (_at(place, *path) for path in paths) if value is not None]
        return sum(stated) / MIB if stated else None
    return read


def _count(*path: str) -> Callable[[dict], float | None]:
    return lambda place: _at(place, *path)


USES = ("held", "device", "uses")
HOST = ("held", "host")

# The columns in their order: the device's memory by use, the process's and the machine's, then what crossed to the
# device and back, then storage.
FIGURES = (
    Figure("vram", Kind.HELD, _mib((*USES, "frame"), (*USES, "essential"), (*USES, "content"))),
    Figure("ram", Kind.HELD, _mib((*HOST, "anonymousResident"), (*HOST, "swapped"), (*HOST, "committedNotResident"))),
    Figure("resident", Kind.HELD, _mib((*HOST, "resident"))),
    Figure("cached", Kind.HELD, _mib(("held", "machine", "fileCache"))),
    Figure("staged", Kind.SPENT, _mib(("spent", "device", "bufferBytes"), ("spent", "device", "imageBytes"))),
    Figure("uploaded", Kind.SPENT, _mib(("spent", "residency", "bytesUploaded"))),
    Figure("again", Kind.SPENT, _mib(("spent", "residency", "bytesUploadedAgain"))),
    Figure("read back", Kind.SPENT, _mib(("spent", "device", "readBackBytes"))),
    Figure("storage", Kind.SPENT, _mib(("spent", "process", "storageReadBytes"))),
    Figure("written", Kind.SPENT, _mib(("spent", "process", "storageWrittenBytes"))),
    Figure("store", Kind.SPENT, _mib(("spent", "store", "readBytes"))),
    Figure("faults", Kind.SPENT, _count("spent", "process", "majorFaults"), digits=0),
    Figure("seconds", Kind.SPENT, _count("spent", "process", "livedSeconds")),
)

LEGEND = ("  vram, ram, resident and cached are what stood at each place's end, the device's memory by use, the\n"
          "  process's anonymous memory, its resident pages of every kind and the machine's pages of files, and the\n"
          "  run's line is their most; the rest is what each place spent, its loading with its frames, and the run's\n"
          "  line their sum: staged for the device, uploaded by residency and what of it had stood before, read back,\n"
          "  read from storage and written to it, read from the content store, faults that waited on storage, and\n"
          "  the seconds it took. MiB but for the last two; - where the system said nothing.")

Row = tuple[float | None, ...]


def read_rows(record: Record, named: str) -> dict[str, Row]:
    """Each place's figures by its name, in the record's order: a name met again is told apart by its count, as
    `view #2`. A record of another version is refused, since its places keep their figures elsewhere."""
    if record.header.get("record") != VERSION:
        raise Refusal(f"{named} is a record of version {record.header.get('record', 1)}, and this reads version "
                      f"{VERSION}: another build wrote it")
    rows: dict[str, Row] = {}
    met: dict[str, int] = {}
    for place in record.places:
        view = str(place["view"])
        met[view] = met.get(view, 0) + 1
        rows[view if met[view] == 1 else f"{view} #{met[view]}"] = tuple(figure.read(place) for figure in FIGURES)
    return rows


def run_row(rows: dict[str, Row]) -> Row:
    """The run's line: a level at its most, what was spent in all; nothing where no place states the figure."""
    run: list[float | None] = []
    for at, figure in enumerate(FIGURES):
        stated = [value for row in rows.values() if (value := row[at]) is not None]
        run.append(None if not stated else max(stated) if figure.kind is Kind.HELD else sum(stated))
    return tuple(run)


def difference(this: Row, that: Row) -> Row:
    return tuple(None if a is None or b is None else a - b for a, b in zip(this, that, strict=True))


def table(rows: dict[str, Row], run: Row, *, signed: bool) -> str:
    """A place a line under the figures' names, and the run's under them."""
    width = max([len(name) for name in rows] + [len("the run")])
    sign = "+" if signed else ""

    def line(name: str, row: Row) -> str:
        cells = ("-" if value is None else f"{value:{sign}.{figure.digits}f}"
                 for figure, value in zip(FIGURES, row, strict=True))
        return f"  {name:<{width}}" + "".join(f" {cell:>10}" for cell in cells)

    lines = [f"  {'':<{width}}" + "".join(f" {figure.name:>10}" for figure in FIGURES)]
    lines += [line(name, row) for name, row in rows.items()]
    lines.append(line("the run", run))
    return "\n".join(lines)


def compare(this: dict[str, Row], that: dict[str, Row]) -> str:
    """Each place both records hold, this one's figures less that one's, the runs' under them; and the places only
    one of them holds, named."""
    both = {name: difference(row, that[name]) for name, row in this.items() if name in that}
    lines = [table(both, difference(run_row(this), run_row(that)), signed=True)]
    for holder, other, word in ((this, that, "this record"), (that, this, "the other")):
        alone = [name for name in holder if name not in other]
        if alone:
            lines.append(f"  only in {word}: {', '.join(alone)}")
    return "\n".join(lines)


def record(args: list[str]) -> int:
    switches = Switches("record", "what a run's record says of memory, the device's traffic and storage, or how long "
                                  "the navigator took")
    switches.add_argument("record", type=named_path,
                          help="a record: a tour's tour.jsonl, a bench's --json, a nav's nav.jsonl")
    switches.add_argument("--against", type=named_path, help="another record, to difference this one from")
    asked = switches.parse_args(args)

    def record_of(path: Path) -> Record:
        if not path.is_file():
            raise Refusal(f"{path} is no file")
        return read_record(read_text(path))

    def rows_of(path: Path) -> dict[str, Row]:
        return read_rows(record_of(path), str(path))

    whole = record_of(asked.record)
    if navtable.is_nav(whole):
        return navtable.report(whole, record_of(asked.against) if asked.against is not None else None)
    this = read_rows(whole, str(asked.record))
    print(table(this, run_row(this), signed=False))
    if asked.against is not None:
        print(f"\nless {asked.against}:")
        print(compare(this, rows_of(asked.against)))
    print("\n" + LEGEND)
    return 0
