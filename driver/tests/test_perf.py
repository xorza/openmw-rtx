import contextlib
import io
import os
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from typing import cast
from unittest import mock

from driver.build import Build
from driver.perf import Measured, _record_offcpu, _report, measured_window, profile
from driver.record import Record
from driver.system import WINDOWS, Refusal, on_path
from driver.tests.fixtures import Asked, AskedBuild


class MeasuredWindowTest(unittest.TestCase):
    def test_the_window_is_every_places_frames_and_seconds_summed(self):
        record = Record({"suite": "default"}, (
            {"view": "a", "frames": 120, "wallSeconds": 2.0},
            {"view": "b", "frames": 30, "wallSeconds": 0.75},
        ), None)
        self.assertEqual(measured_window(record), Measured(150, 2.75))
        self.assertEqual(measured_window(Record({}, (), None)), Measured(0, 0.0))

    @unittest.skipIf(WINDOWS, "profile is Linux's")
    def test_a_line_that_names_its_own_record_is_refused(self):
        with self.assertRaises(Refusal) as refused:
            profile(Build("release"), ["--json=mine.json"])
        self.assertIn("--json", str(refused.exception))


@unittest.skipIf(on_path("perf") is None, "profile is perf's")
class ProfileOutTest(unittest.TestCase):
    def test_a_folder_named_from_the_drivers_directory_reaches_the_harness_whole(self):
        with tempfile.TemporaryDirectory() as started, contextlib.chdir(started):
            here = Path(started).resolve()
            with self.assertRaises(Asked) as asked:
                profile(cast(Build, AskedBuild(here / "build")), ["--out=mine"])
            self.assertIn(f"--json={here / 'mine' / 'bench.jsonl'}", asked.exception.args)
            self.assertIn(f"--perf-control={here / 'mine' / 'control.fifo'}", asked.exception.args)
            self.assertEqual([path.name for path in (here / "mine").iterdir()], [], "the fifo, taken away again")


@unittest.skipIf(WINDOWS, "profile is Linux's")
class ReportTest(unittest.TestCase):
    def test_a_report_perf_failed_at_ends_the_verb_and_leaves_no_older_one(self):
        with tempfile.TemporaryDirectory() as folder:
            out = Path(folder)
            perf = out / "perf"
            perf.write_text("#!/bin/sh\necho 'incompatible file format' >&2\nexit 129\n")
            perf.chmod(0o755)
            (out / "bench.jsonl").write_text('{"header": {}}\n{"place": {"frames": 1, "wallSeconds": 1.0}}\n')
            for stale in ("cpu-self.txt", "cpu.folded", "cpu.svg", "blocked-self.txt"):
                (out / stale).write_text("the last run's")
            with (mock.patch.dict(os.environ, {"PATH": f"{out}{os.pathsep}{os.environ['PATH']}"}),
                  self.assertRaises(subprocess.CalledProcessError) as failed):
                _report(out / "cpu.data", out, "cpu", False)
            self.assertEqual(failed.exception.returncode, 129)
            self.assertEqual(failed.exception.stderr, "incompatible file format\n")
            self.assertEqual(sorted(path.name for path in out.iterdir()), ["bench.jsonl", "blocked-self.txt", "perf"])


@unittest.skipIf(WINDOWS, "profile is Linux's")
class RecordOffcpuTest(unittest.TestCase):
    """A harness and a recorder that are each a line of Python: the recorder is handed `-p <pid>` as
    perf is, so it can say which harness it was attached to."""

    def setUp(self):
        self.folder = Path(tempfile.mkdtemp())
        self.env = dict(os.environ)

    def tearDown(self):
        for path in self.folder.iterdir():
            path.unlink()
        self.folder.rmdir()

    def python(self, code: str, *args: str) -> list[str]:
        return [sys.executable, "-c", code, *args]

    def test_a_recorder_that_refused_is_reported_by_its_own_status(self):
        log = io.StringIO()
        with contextlib.redirect_stdout(io.StringIO()), contextlib.redirect_stderr(io.StringIO()) as told:
            code = _record_offcpu(self.folder, self.env, self.python("import sys; sys.exit(3)"),
                                  self.python("print('frame'); import sys; sys.exit(1)"), log)
        self.assertEqual(code, 3, "the harness's status where perf refused")
        self.assertIn("perf exited with 3", told.getvalue())
        self.assertEqual(log.getvalue(), "frame\n")

        with contextlib.redirect_stdout(io.StringIO()):
            self.assertEqual(_record_offcpu(self.folder, self.env, self.python("pass"),
                                            self.python("import sys; sys.exit(4)"), log), 4)

    def test_a_reader_that_stops_takes_the_harness_down(self):
        class Closed(io.StringIO):
            def write(self, text: str) -> int:
                raise BrokenPipeError

        attached = self.folder / "attached"
        recorder = self.python("import sys; open(sys.argv[1], 'w').write(sys.argv[3])", str(attached))
        harness = self.python("import time; print('frame', flush=True); time.sleep(30)")
        with contextlib.redirect_stdout(io.StringIO()), self.assertRaises(BrokenPipeError):
            _record_offcpu(self.folder, self.env, recorder, harness, Closed())
        with self.assertRaises(ProcessLookupError, msg="the harness outlived its reader"):
            os.kill(int(attached.read_text()), 0)


if __name__ == "__main__":
    unittest.main()
