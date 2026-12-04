import contextlib
import io
import os
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from typing import cast

from omw.build import Build
from omw.heap import heap, heap_line, memory_total_bytes, reached_cap, record
from omw.system import WINDOWS, Refusal, on_path, output
from omw.tests.fixtures import Asked, AskedBuild


def user_manager() -> bool:
    """Whether a systemd user manager answers here, which a container's CI job has none of."""
    return (on_path("systemd-run") is not None and on_path("systemctl") is not None
            and subprocess.run(["systemctl", "--user", "show-environment"], capture_output=True,
                               check=False).returncode == 0)


class HeapLineTest(unittest.TestCase):
    def test_the_machines_memory_is_meminfos_total_in_bytes(self):
        meminfo = "MemTotal:       65536004 kB\nMemFree:         1024000 kB\nSwapTotal:      33554428 kB\n"
        self.assertEqual(memory_total_bytes(meminfo), 65536004 * 1024)
        with self.assertRaises(Refusal):
            memory_total_bytes("MemFree:         1024000 kB\n")

    def test_the_tour_runs_under_heaptrack_in_a_capped_scope_without_swap_and_opens_nothing(self):
        recording = Path("out/heap")
        line = heap_line("omw-heap-7", recording, 3 * 1024 ** 3, ["./openmw-rtxtool", "tour", "--legs=1"])
        self.assertEqual(line, ["systemd-run", "--user", "--scope", "--quiet", "--unit=omw-heap-7",
                                "-p", "MemoryMax=3221225472", "-p", "MemorySwapMax=0", "-p", "OOMPolicy=kill",
                                "heaptrack", "--record-only", "-o", str(recording),
                                "./openmw-rtxtool", "tour", "--legs=1"])

    @unittest.skipIf(WINDOWS, "heap is Linux's")
    def test_a_line_that_names_its_own_hang_limit_or_no_memory_is_refused(self):
        for line, named in ((["--hang-seconds=30"], "--hang-seconds"), (["--memory-cap=0"], "--memory-cap"),
                            (["--memory-cap=-4"], "--memory-cap")):
            with self.subTest(line=line), self.assertRaises(Refusal) as refused:
                heap(Build("release"), line)
            self.assertIn(named, str(refused.exception))


@unittest.skipIf(on_path("heaptrack") is None or on_path("systemd-run") is None, "heap is heaptrack's in a scope")
class HeapOutTest(unittest.TestCase):
    def test_a_folder_named_from_the_drivers_directory_reaches_the_tour_whole(self):
        with tempfile.TemporaryDirectory() as started, contextlib.chdir(started):
            here = Path(started).resolve()
            with self.assertRaises(Asked) as asked:
                heap(cast(Build, AskedBuild(here / "build")), ["--out=mine", "--expected=mfr"])
            self.assertEqual(asked.exception.args, ("tour", "--hang-seconds=0", f"--out={here / 'mine' / 'tour'}",
                                                    "--legs=1", "--expected=mfr"))


class Stopped(Exception):
    pass


class ClosedLog(io.StringIO):
    """A log whose reader went away at the run's first line, as `omw heap | head -0` does to the terminal."""

    def write(self, text: str) -> int:
        raise Stopped


@unittest.skipUnless(user_manager(), "a scope is the systemd user manager's")
class RecordTest(unittest.TestCase):
    def setUp(self):
        # A scope of the test's own: systemd may still hold the last one's name.
        self.unit = f"omw-heap-test-{os.getpid()}-{id(self)}"
        self.scope = ["systemd-run", "--user", "--scope", "--quiet", f"--unit={self.unit}"]

    def record(self, command: list[str], log: io.StringIO) -> int:
        with contextlib.redirect_stdout(io.StringIO()):
            return record(self.unit, command, Path.cwd(), dict(os.environ), log)

    def state(self) -> str:
        return output(["systemctl", "--user", "show", f"{self.unit}.scope", "--property=ActiveState",
                       "--value"]).strip()

    def test_the_runs_status_and_what_it_printed_are_the_scopes(self):
        log = io.StringIO()
        code = self.record([*self.scope, sys.executable, "-c", "print('leg 1'); raise SystemExit(3)"], log)
        self.assertEqual(code, 3)
        self.assertEqual(log.getvalue(), "leg 1\n")
        self.assertFalse(reached_cap(self.unit), "a run that ended by itself")

    def test_a_driver_that_ends_takes_the_scope_and_what_it_started_down(self):
        # A child of the scope's first process that outlives it, as the harness outlives heaptrack's script.
        child = ("import subprocess, sys, time; "
                 "subprocess.Popen([sys.executable, '-c', 'import time; time.sleep(60)']); "
                 "print('started', flush=True); time.sleep(60)")
        with self.assertRaises(Stopped):
            self.record([*self.scope, sys.executable, "-c", child], ClosedLog())
        self.assertEqual(self.state(), "inactive", "a scope with nothing left in it")

    def test_a_scope_that_outgrew_its_cap_ends_whole_and_says_so(self):
        hog = "held = b'x' * (256 * 1024 ** 2); print('still here')"
        capped = heap_line(self.unit, Path("unused"), 64 * 1024 ** 2, [])
        log = io.StringIO()
        code = self.record([*capped[:capped.index("heaptrack")], sys.executable, "-c", hog], log)
        self.assertEqual(code, 128 + 9)
        self.assertEqual(log.getvalue(), "")
        self.assertTrue(reached_cap(self.unit))
        self.assertFalse(reached_cap(self.unit), "a scope told of once is forgotten")
