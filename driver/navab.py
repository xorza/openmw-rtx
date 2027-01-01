"""`omw [flavour] nav --ab[=<revision>] [--each=<label>:<args>] [--only=<steps>] [--out=<dir>] [nav args]`: the tree as
it stands against an older revision of it (`driver.revision`), `HEAD` unless named, over each content named, or the
player's. In steps, each told as soon as it is done:

- `edges`: the pathgrids' edges that lost a way and those that got one;
- `walkers`: the legs that no longer arrive;
- `meshes`: every mesh of the world built by both, and the places where one moved;
- `times`: each stage of a tile's build on the content's own tiles.

**The tree's own tiles are built into an empty store at each run**: a change that moves a tile and has not raised
`Nav::TileStore::sVersion` yet would otherwise read the tiles of the code before it, and differ in nothing."""

import re
import shutil
import sys
from dataclasses import dataclass
from pathlib import Path

from driver.build import Build
from driver.exitstatus import ExitStatus, worst
from driver.record import read_record
from driver.revision import TREE_LOCK, Revision, complaints, omw_line, run_logged
from driver.system import ROOT, Refusal, Switches, exclusive, fresh_folder, named_path, read_text
from driver.tour import Content, contents_of

STEPS = ("edges", "walkers", "meshes", "times")

# What a step that ended so found. The bench judges what was built and no time, which its table tells.
FOUND = {
    "edges": {ExitStatus.PASSED: "none worse", ExitStatus.DIFFERED: "some worse"},
    "walkers": {ExitStatus.PASSED: "none worse", ExitStatus.DIFFERED: "some worse"},
    "meshes": {ExitStatus.PASSED: "none moved", ExitStatus.DIFFERED: "some moved"},
    "times": {ExitStatus.PASSED: "same output, times above", ExitStatus.DIFFERED: "output moved, times above"},
}

# The bench, and one tile in how many of the content's it builds.
BENCH = "openmw_nav_benchmark"
TILES_EVERY = 400

# What a run prints beside its report: its log and its build's, and what CMake warns of.
LOG_LINE = re.compile(r"\[\d\d:\d\d:\d\d\.\d+ .\] |\[\d+/\d+\] |nav: \d+ processes")
CMAKE_WARNING = re.compile(r"^CMake Warning.*\n(?:  .*\n)+", re.MULTILINE)

# Where the walkers' report begins, past each leg's own lines.
WALKERS_TOLD = re.compile(r"^\d+ of \d+ legs arrived$", re.MULTILINE)


def _is_ab(arg: str) -> bool:
    return arg == "--ab" or arg.startswith("--ab=")


def wants_ab(args: list[str]) -> bool:
    return any(_is_ab(arg) for arg in args)


@dataclass(frozen=True)
class Plan:
    revision: str
    contents: tuple[Content, ...]
    steps: tuple[str, ...]
    out: Path | None
    rest: tuple[str, ...]


def plan(args: list[str]) -> Plan:
    switches = Switches("nav", "this tree's navigator against an older revision's; the rest goes to every run")
    switches.add_argument("--each", action="append", default=[], help="<label>:<args>, the line that loads one content")
    switches.add_argument("--only", help=f"the steps to run, comma separated: {', '.join(STEPS)}")
    switches.add_argument("--out", type=named_path, help="where the runs go, the build's `nav-ab` if not given")
    # Read by hand: for an option whose value may be left out, `argparse` takes the next word that has a space in it, as
    # a cell's name has.
    revision = [arg for arg in args if _is_ab(arg)][-1].partition("=")[2] or "HEAD"
    asked, rest = switches.parse_known_args([arg for arg in args if not _is_ab(arg)])
    steps = tuple(asked.only.split(",")) if asked.only is not None else STEPS
    for step in steps:
        if step not in STEPS:
            raise Refusal(f"--only names no step called {step!r}: {', '.join(STEPS)}")
    for arg in rest:
        if arg.split("=", 1)[0] in ("--walkers", "--tiles", "--build", "--part", "--parts", "--join", "--against",
                                    "--content-cache", "--cpus", "--every"):
            raise Refusal(f"nav --ab sets {arg} itself, or has a step for it")
    contents = contents_of(asked.each) or (Content("player", ()),)
    return Plan(revision, contents, tuple(step for step in STEPS if step in steps), asked.out, tuple(rest))


def told(log: str) -> str:
    """A run's report, without the lines of its log and its build."""
    report = "\n".join(line for line in CMAKE_WARNING.sub("", log).splitlines() if not LOG_LINE.match(line)).strip("\n")
    walkers = WALKERS_TOLD.search(report)
    return report if walkers is None else report[walkers.start():]


def is_whole(step: str, ended: int, folder: Path) -> bool:
    """Whether a run got to its end and left its record in `folder`. An edge a larger walker alone passes fails its run,
    and the record is whole all the same."""
    crossed = folder / "crossed.cfg"
    if step == "edges" and ended == ExitStatus.FAILED:
        return crossed.is_file() and crossed.stat().st_size > 0
    return ended in (ExitStatus.PASSED, ExitStatus.DIFFERED)


def _digest(folder: Path) -> str:
    """Of every mesh `nav --build` built, with their keys."""
    build = read_record(read_text(folder / "nav.jsonl")).build
    assert build is not None
    return build["digest"]


class Comparison:
    """One run of `nav --ab`: the two sides, and where each keeps what it makes."""

    def __init__(self, build: Build, asked: Plan, older: Revision, out: Path):
        self.flavour = build.flavour
        self.asked = asked
        self.trees = {"before": older.tree, "after": ROOT}
        self.stores = {"before": older.store(), "after": out / "nav-ab-store"}
        self.out = out

    def omw(self, side: str, log: str, *args: str | Path, **env: str) -> int:
        return run_logged(omw_line(self.trees[side], self.flavour, *args), self.out / f"{log}-{side}.log", **env)

    def build(self) -> None:
        targets = ["openmw-rtxtool", *([BENCH] if "times" in self.asked.steps else [])]
        # This tree first, as its build is the short one and the likelier to fail.
        for side in ("after", "before"):
            if self.omw(side, "build", "build", *targets) != 0:
                raise Refusal(f"the tree {side} did not build, see {self.out / f'build-{side}.log'}")

    def nav(self, side: str, content: Content, step: str, *args: str | Path) -> int:
        # Emptied, so a run that broke is never judged by the record of one before it.
        folder = fresh_folder(self.folder(side, content, step))
        return self.omw(side, f"{content.label}-{step}", "nav", *content.args, *self.asked.rest, *args,
                        f"--content-cache={self.stores[side]}", f"--out={folder}")

    def folder(self, side: str, content: Content, step: str) -> Path:
        return self.out / f"{content.label}-{step}-{side}"

    def step(self, content: Content, step: str) -> int:
        """Runs `step` on both sides, prints what the later says of the earlier, and answers how it ended."""
        if step == "times":
            return self.times(content)
        args = {"edges": (), "walkers": ("--walkers",), "meshes": ("--build", "--cpus=all")}[step]
        before, after = (self.folder(side, content, step) for side in ("before", "after"))
        if not is_whole(step, self.nav("before", content, step, *args), before):
            return self.broke(content, step, "before")
        # A revision from before `nav --build` kept its meshes has none to compare, but the digest of them all.
        listed = step != "meshes" or (before / "meshes.cfg").is_file()
        ended = self.nav("after", content, step, *args, *([f"--against={before}"] if listed else []))
        if not is_whole(step, ended, after):
            return self.broke(content, step, "after")
        print(told(read_text(self.out / f"{content.label}-{step}-after.log")), flush=True)
        if listed:
            return ended
        print("\nbefore, which kept no list of its meshes:\n"
              + told(read_text(self.out / f"{content.label}-{step}-before.log")), flush=True)
        if _digest(before) == _digest(after):
            return ended
        print("the digests differ: a mesh moved, or the store's version alone, which is in every key", flush=True)
        return ExitStatus.DIFFERED

    def times(self, content: Content) -> int:
        tiles = self.out / f"{content.label}.tiles"
        if self.nav("after", content, "tiles", f"--tiles={tiles}", f"--every={TILES_EVERY}") != ExitStatus.PASSED:
            return self.broke(content, "tiles", "after")
        kept = self.out / f"{content.label}-times-before.json"
        name = f"{content.label}-times"
        if self.omw("before", name, "micro", "nav", f"--out={kept}", OPENMW_NAV_BENCH_TILES=str(tiles)) != 0:
            return self.broke(content, "times", "before")
        ended = self.omw("after", name, "micro", "nav", f"--against={kept}", OPENMW_NAV_BENCH_TILES=str(tiles))
        if ended not in (ExitStatus.PASSED, ExitStatus.DIFFERED):
            return self.broke(content, "times", "after")
        print(told(read_text(self.out / f"{name}-after.log")), flush=True)
        return ended

    def broke(self, content: Content, step: str, side: str) -> int:
        log = self.out / f"{content.label}-{step}-{side}.log"
        for told_in in (log, complaints(log)):
            print("\n".join(read_text(told_in).splitlines()[-20:]), file=sys.stderr)
        print(f"{content.label}, {step}: the run {side} broke, see {log}", file=sys.stderr, flush=True)
        return ExitStatus.FAILED


def ab(build: Build, args: list[str]) -> int:
    asked = plan(args)
    with exclusive(TREE_LOCK, "comparing with an older revision"):
        return compare(build, asked)


def compare(build: Build, asked: Plan) -> int:
    older = Revision(asked.revision)
    out = fresh_folder(build.dir / "nav-ab") if asked.out is None else asked.out
    out.mkdir(parents=True, exist_ok=True)
    compared = Comparison(build, asked, older, out)
    # Left by a run that was stopped.
    shutil.rmtree(compared.stores["after"], ignore_errors=True)
    print(f"nav: this tree against {older.commit[:12]}, both built first", flush=True)
    compared.build()
    ended: dict[tuple[str, str], int] = {}
    for content in asked.contents:
        for step in asked.steps:
            print(f"\n== {content.label}, {step}", flush=True)
            ended[content.label, step] = compared.step(content, step)
    shutil.rmtree(compared.stores["after"], ignore_errors=True)

    print()
    for (label, step), status in ended.items():
        found = FOUND[step].get(ExitStatus(status), "failed")
        print(f"  {label:<16} {step:<8} {found}")
    print(f"\nthe runs are in {out}")
    return worst(ended.values())
