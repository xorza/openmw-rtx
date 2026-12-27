"""`omw heap [--out=<dir>] [--memory-cap=<GiB>] [tour args]`: the harness's heap under heaptrack, over a tour's
first leg unless the line names its legs, in the release build, whose line tables name a frame's source.
**In a scope with a memory cap and no swap**: heaptrack's interpreter outgrew a desk's memory over a Repack tour
and took the desktop down; at the cap the scope ends whole (`OOMPolicy=kill`), since a harness left running after
its interpreter was killed would end well over half a recording. **The hang watch off** (`--hang-seconds=0`):
heaptrack holds every thread that allocates at its pipe (`docs/architecture.md`). **`--record-only`**, so
heaptrack opens no window when the run ends. The run's status is the tour's: a content's known findings fail it
unless the line names them (`--expected=<content>`)."""

import os
import re
import subprocess
import sys
from pathlib import Path
from typing import IO

from driver.build import Build
from driver.system import WINDOWS, Refusal, Switches, named_path, read_text, require, status, tee

MEMINFO = Path("/proc/meminfo")


def memory_total_bytes(meminfo: str) -> int:
    """`MemTotal` of `/proc/meminfo`, which states it in kibibytes."""
    found = re.search(r"^MemTotal:\s+(\d+) kB$", meminfo, re.MULTILINE)
    if found is None:
        raise Refusal(f"{MEMINFO} states no MemTotal")
    return int(found[1]) * 1024


def heap_line(unit: str, recording: Path, cap_bytes: int, tour: list[str]) -> list[str]:
    """The tour under heaptrack in the scope `unit`, which the cap ends without the session around it."""
    return ["systemd-run", "--user", "--scope", "--quiet", f"--unit={unit}",
            "-p", f"MemoryMax={cap_bytes}", "-p", "MemorySwapMax=0", "-p", "OOMPolicy=kill",
            "heaptrack", "--record-only", "-o", str(recording), *tour]


def record(unit: str, line: list[str], cwd: Path, env: dict[str, str], log: IO[str]) -> int:
    """`line`, which starts the scope `unit`, to its end. **The scope is ended with the driver**, so
    `omw heap | head` leaves nothing on the card: heaptrack's script, told to end, stops its interpreter and
    leaves the harness running."""
    with subprocess.Popen(line, cwd=cwd, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                          encoding="utf-8", errors="replace") as recorded:
        try:
            tee(recorded, log)
            return status(recorded.wait())
        finally:
            if recorded.poll() is None:
                subprocess.run(["systemctl", "--user", "stop", f"{unit}.scope"], check=False)


def reached_cap(unit: str) -> bool:
    """Whether the scope `unit` ended at its memory cap, which systemd keeps of a scope that failed until told to
    forget it."""
    scope = f"{unit}.scope"
    shown = subprocess.run(["systemctl", "--user", "show", scope, "--property=Result", "--value"],
                           capture_output=True, encoding="utf-8", errors="replace", check=False)
    if shown.stdout.strip() != "oom-kill":
        return False
    subprocess.run(["systemctl", "--user", "reset-failed", scope], check=False)
    return True


def heap(build: Build, args: list[str]) -> int:
    if WINDOWS:
        raise Refusal("heap is heaptrack's, and heaptrack is Linux's")
    switches = Switches("heap", "the harness's heap under heaptrack, in a scope with a memory cap, over a tour's "
                                "first leg; the rest of the line goes to `tour`, `--legs=` or `--every=` among it")
    switches.add_argument("--out", type=named_path, default=build.dir / "heap",
                          help="where the recording, the tour's log and its record go")
    switches.add_argument("--memory-cap", type=int, metavar="GiB",
                          help="what the run and heaptrack's interpreter may hold together; half the machine's "
                               "memory unless named")
    asked, extra = switches.parse_known_args(args)
    named = {arg.split("=", 1)[0] for arg in extra}
    if "--hang-seconds" in named:
        raise Refusal("heap runs with the hang watch off, so it names --hang-seconds itself")
    if asked.memory_cap is not None and asked.memory_cap < 1:
        raise Refusal(f"heap: --memory-cap is a whole number of GiB, one at least, and not {asked.memory_cap}")
    require("heaptrack", "it is what records the heap: heaptrack")
    require("systemd-run", "it is what holds the run to the memory cap: systemd")
    out: Path = asked.out
    cap_bytes = (memory_total_bytes(read_text(MEMINFO)) // 2 if asked.memory_cap is None
                 else asked.memory_cap * 1024 ** 3)
    # One leg unless told otherwise: the recording of a whole tour is what outgrew the desk.
    legs = [] if named & {"--legs", "--every"} else ["--legs=1"]

    tour = [str(part) for part in build.harness_line("tour", "--hang-seconds=0", f"--out={out / 'tour'}", *legs,
                                                     *extra)]
    out.mkdir(parents=True, exist_ok=True)
    unit = f"omw-heap-{os.getpid()}"
    with (out / "tour.txt").open("w", encoding="utf-8") as log:
        code = record(unit, heap_line(unit, out / "heap", cap_bytes, tour), build.dir, build.env, log)
    if code != 0 and reached_cap(unit):
        print(f"heap: the run reached its memory cap of {cap_bytes / 1024 ** 3:.1f} GiB and was ended; "
              "--memory-cap names another", file=sys.stderr)
    return code
