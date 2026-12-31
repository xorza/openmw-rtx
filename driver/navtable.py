"""What a `nav` run was timed at (`nav.jsonl`, `driver.record`), a figure a line: how long the world's tiles took to
build, or each kind of question to answer. Against another run's, each figure's change, and whether the two built the
same tiles."""

from collections.abc import Iterator

from driver.exitstatus import ExitStatus
from driver.record import Record
from driver.system import Refusal

SHARED = "shared"


def is_nav(record: Record) -> bool:
    return record.build is not None or bool(record.questions)


def figures(record: Record) -> dict[str, float]:
    """Every figure by its name, which ends in its unit."""
    return dict(_figures(record))


def _figures(record: Record) -> Iterator[tuple[str, float]]:
    if record.build is not None:
        yield "wall, s", record.build["seconds"]
        if record.build["cpuSeconds"] is not None:
            yield "processors, s", record.build["cpuSeconds"]
        for kind, took in record.build["placeMs"].items():
            if took["count"]:
                yield from _spread(kind, "ms", took)
        for kind, polygons in record.build["polygons"].items():
            yield f"{kind}, meshes", polygons["count"]
        yield "stored, MiB", record.build["storedBytes"] / (1 << 20)
    for asked in record.questions:
        yield from _spread(f"{asked['walker']} {asked['asked']}", "us", asked["us"])


def _spread(name: str, unit: str, spread: dict) -> Iterator[tuple[str, float]]:
    yield f"{name}, mean, {unit}", spread["sum"] / spread["count"]
    yield f"{name}, p99, {unit}", spread["p99"]
    yield f"{name}, longest, {unit}", spread["most"]


def refuse_unlike(this: Record, that: Record) -> None:
    """Two runs that did not do the same thing under the same terms: their difference would not be the code's."""
    for key in this.header[SHARED]:
        if this.header.get(key) != that.header.get(key):
            raise Refusal(f"the two ran under different `{key}`, {this.header.get(key)!r} against "
                          f"{that.header.get(key)!r}: their times are of different work")


def table(now: dict[str, float], was: dict[str, float] | None = None) -> str:
    names = [*now, *(name for name in was or {} if name not in now)]
    width = max(len(name) for name in names)
    lines = []
    for name in names:
        after = now.get(name)
        line = f"  {name:<{width}}"
        if was is not None:
            before = was.get(name)
            line += f" {_cell(before)} ->"
            change = f"{(after - before) / before:+8.1%}" if before and after is not None else ""
            line += f" {_cell(after)} {change}"
        else:
            line += f" {_cell(after)}"
        lines.append(line.rstrip())
    return "\n".join(lines)


def _cell(value: float | None) -> str:
    return f"{'-' if value is None else f'{value:.0f}' if isinstance(value, int) else f'{value:.2f}':>12}"


def report(this: Record, that: Record | None) -> int:
    if that is None:
        print(table(figures(this)))
        return ExitStatus.PASSED
    if not is_nav(that):
        raise Refusal("one of the two records is a nav's and the other is not")
    refuse_unlike(this, that)
    print(table(figures(this), figures(that)))
    if this.build is None or that.build is None:
        return ExitStatus.PASSED
    same = this.build["digest"] == that.build["digest"]
    print("  the tiles built are " + ("the same" if same else "OTHERS"))
    return ExitStatus.PASSED if same else ExitStatus.DIFFERED
