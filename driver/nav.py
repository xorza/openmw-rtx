"""`omw [flavour] nav [--parts=N] [nav args]`: every pathgrid's edges asked in several processes at once, each
loading its share of the places (`nav --part`), and their records joined into one (`nav --join`), which gives the
verdict and the same bytes however many there were. What takes the time is loading places one after another on one
thread, so a second process is a second thread of it. Any other use of `nav` goes to the harness as it stands.

**The first part starts alone**, until the world's tiles are prepared: on a store without them, as after a change to a
tile's build, every part would prepare the same ones, which took four of them 56 s where one takes 13 with every CPU.

**One part where the questions are to be timed** (`--parts=1`): parts take the CPU from each other, so a joined run
says how the edges came out and never how long a path took."""

import sys
import time
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

from driver.build import Build
from driver.exitstatus import ExitStatus, worst
from driver.system import Refusal, Switches, available_memory_bytes, fresh_folder, read_text

# What does something else than ask every place, and what is a part already.
WHOLE = ("--walkers", "--tiles", "--build", "--cell", "--part", "--join", "--help")

# A part of the largest mod list measured peaked under this.
PART_BYTES = 8 << 30

PARTS_MOST = 8

# The file a part writes into its folder once the tiles are prepared (`RtxTool::NavAsk::mBegun`).
BEGUN = "begun"


def wants_parts(args: list[str]) -> bool:
    return not any(arg.split("=", 1)[0] in WHOLE for arg in args)


def parts_for(available_bytes: int) -> int:
    return max(1, min(PARTS_MOST, available_bytes // PART_BYTES))


def run(build: Build, args: list[str]) -> int:
    switches = Switches("nav", "the pathgrids' edges asked in several processes; the rest of the line goes to each")
    switches.add_argument("--parts", type=int, help="processes, as many as the free memory holds if not given")
    switches.add_argument("--cpus", help="the harness's own; every one for parts if not given, as none is timed")
    # As written, for the harness reads them from the build's folder in every other use of `nav`.
    switches.add_argument("--out", help="where the record goes, the build's `nav` if not given")
    switches.add_argument("--against", help="the folder of an earlier run to hold this one to")
    asked, rest = switches.parse_known_args(args)
    if asked.parts is not None and asked.parts < 1:
        raise Refusal(f"--parts={asked.parts} is not a count of one or more")
    parts: int = asked.parts or parts_for(available_memory_bytes())
    ends = [f"{switch}={value}" for switch, value in (("--out", asked.out), ("--against", asked.against)) if value]

    # Built once: `Build.harness` builds at every call, and the parts start together.
    line = build.harness_line("nav", *rest)
    if parts == 1:
        cpus = [f"--cpus={asked.cpus}"] if asked.cpus else []
        return build.run_here([*line, *cpus, *ends]).returncode

    folder = fresh_folder(build.dir / "nav-parts")

    def ask(part: int) -> int:
        with (folder / f"{part}.log").open("w", encoding="utf-8") as log:
            return build.run_here([*line, f"--cpus={asked.cpus or 'all'}", f"--part={part}/{parts}",
                                   f"--out={folder / str(part)}"], stdout=log, stderr=log).returncode

    print(f"nav: {parts} processes, their logs in {folder}", flush=True)
    numbers = range(1, parts + 1)
    with ThreadPoolExecutor(parts) as pool:
        first = pool.submit(ask, 1)
        while not first.done() and not (folder / "1" / BEGUN).is_file():
            time.sleep(0.05)
        others = [] if first.done() and first.result() else [pool.submit(ask, part) for part in numbers[1:]]
        ended = [part.result() for part in (first, *others)]
    for part, status in enumerate(ended, 1):
        if status != ExitStatus.PASSED:
            log: Path = folder / f"{part}.log"
            tail = "\n".join(read_text(log).splitlines()[-20:])
            print(f"part {part} ended {status}, see {log}:\n{tail}", file=sys.stderr, flush=True)
    if any(ended):
        return worst(ended)
    return build.run_here([*line, *(f"--join={folder / str(part)}" for part in numbers), *ends]).returncode
