import contextlib
import io
import re
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

from driver.build import Build
from driver.exitstatus import ExitStatus
from driver.repeat import FRAME, repeat
from driver.system import ROOT, Refusal, read_text

# A harness that passes and leaves a child holding its output for 0.3 s, as the crash monitor does.
OUTLIVED = ("import subprocess, sys; "
            "subprocess.Popen([sys.executable, '-c', 'import time; time.sleep(0.3)'], stdout=sys.stdout); "
            "print('identical')")


class _Built:
    """A build whose folder is a scratch one, which `repeat` keeps its runs under."""

    def __init__(self) -> None:
        self.dir = Path(tempfile.mkdtemp(prefix="omw-repeat-test-"))

    def build_harness(self) -> None:
        pass


class OutlivedHarness(_Built):
    def harness(self, verb: str, *args, **options) -> subprocess.CompletedProcess:
        return subprocess.run([sys.executable, "-c", OUTLIVED], check=False, **options)


class StatusHarness(_Built):
    """A harness whose first run passes and whose every later run ends with `status`, saying nothing
    the report would."""

    def __init__(self, status: int):
        super().__init__()
        self.status = status
        self.runs = 0

    def harness(self, verb: str, *args, **options) -> subprocess.CompletedProcess:
        code = 0 if self.runs == 0 else self.status
        self.runs += 1
        return subprocess.CompletedProcess(args, code, stdout=b"a report in other words\n")


class RecordingHarness(_Built):
    """A harness whose every run passes, and which keeps the line of each."""

    def __init__(self) -> None:
        super().__init__()
        self.lines: list[tuple] = []

    def harness(self, verb: str, *args, **options) -> subprocess.CompletedProcess:
        self.lines.append(args)
        return subprocess.CompletedProcess(args, 0, stdout=b"identical\n")


class RaisingHarness(_Built):
    """A build whose harness fails to build, or whose first run is interrupted, as a key press does."""

    def __init__(self, builds: bool):
        super().__init__()
        self.builds = builds

    def build_harness(self) -> None:
        if not self.builds:
            raise subprocess.CalledProcessError(1, ["cmake", "--build"])

    def harness(self, verb: str, *args, **options) -> subprocess.CompletedProcess:
        raise KeyboardInterrupt


class RepeatTest(unittest.TestCase):
    def built(self, harness):
        self.addCleanup(shutil.rmtree, harness.dir, ignore_errors=True)
        return harness

    def test_the_runs_go_under_the_builds_folder_once_the_harness_is_built_and_replace_the_last(self):
        unbuilt = self.built(RaisingHarness(builds=False))
        with self.assertRaises(subprocess.CalledProcessError):
            repeat(unbuilt, [])
        self.assertFalse((unbuilt.dir / "repeat").exists(), "the folder is made only once the harness is built")

        # What the last run left is gone before the first run of this one, which a key press then ends.
        interrupted = self.built(RaisingHarness(builds=True))
        (interrupted.dir / "repeat").mkdir()
        (interrupted.dir / "repeat" / "7.log").write_text("the run before\n")
        with self.assertRaises(KeyboardInterrupt):
            repeat(interrupted, [])
        self.assertEqual(list((interrupted.dir / "repeat").iterdir()), [])

    def test_a_pair_is_judged_by_its_status_and_not_by_its_report_and_the_verb_ends_in_its_class(self):
        cases = ((ExitStatus.DIFFERED, ExitStatus.DIFFERED, "NOT repeatable"),
                 (ExitStatus.FAILED, ExitStatus.FAILED, "the run itself failed"),
                 (ExitStatus.REFUSED, ExitStatus.REFUSED, "the run itself failed"),
                 (-11, ExitStatus.FAILED, "the run itself failed"))
        for status, judged, says in cases:
            with self.subTest(status=status):
                harness = self.built(StatusHarness(status))
                errors = io.StringIO()
                with contextlib.redirect_stdout(io.StringIO()), contextlib.redirect_stderr(errors):
                    self.assertEqual(repeat(harness, []), judged)
                self.assertIn(says, errors.getvalue())
                self.assertTrue((harness.dir / "repeat" / "1.log").is_file(), "the runs stay to be read")

    def test_a_pair_that_agreed_leaves_no_folder_though_a_child_outlived_the_run(self):
        harness = self.built(OutlivedHarness())
        with contextlib.redirect_stdout(io.StringIO()):
            self.assertEqual(repeat(harness, []), 0)
        self.assertFalse((harness.dir / "repeat").exists())

    def test_the_frame_is_the_harness_check_s_own(self):
        text = read_text(ROOT / "apps" / "rtxtool" / "line" / "framed.hpp")
        stated = re.search(r"inline constexpr FrameSize sCheckFrame\{ \.mWidth = (\d+), \.mHeight = (\d+) \};", text)
        self.assertIsNotNone(stated)
        self.assertEqual(f"{stated.group(1)}x{stated.group(2)}", FRAME)

    def test_every_run_walks_at_the_frame_unless_the_line_names_a_size(self):
        # A size the line names replaces the frame and is not said beside it, which `bench` would refuse.
        cases = [
            ([], [f"--size={FRAME}"]),
            (["--size=1920x1080"], ["--size=1920x1080"]),
            (["--size", "640x360"], ["--size"]),
        ]
        for args, sizes in cases:
            with self.subTest(args=args):
                harness = self.built(RecordingHarness())
                with contextlib.redirect_stdout(io.StringIO()):
                    self.assertEqual(repeat(harness, ["--pairs=2", *args]), 0)
                self.assertEqual(len(harness.lines), 3, "two pairs are three runs")
                for line in harness.lines:
                    named = [arg for arg in line if str(arg).split("=", 1)[0] == "--size"]
                    self.assertEqual(named, sizes)

    def test_a_line_that_moves_the_walk_is_refused_before_anything_builds(self):
        walk = "repeat walks `one-cell-walk` for six seconds, always, and {} would move it"
        cases = [
            (["--views=seyda-neen-ship"], walk.format("--views=seyda-neen-ship")),
            (["--suite", "bounce"], walk.format("--suite")),
            (["--seconds=2"], walk.format("--seconds=2")),
            (["--frames=60"], walk.format("--frames=60")),
            (["--pairs=0"], "--pairs=0 is not a count of one or more"),
            (["--upscaler=fsr"], "repeat sets --upscaler itself, on every run"),
            (["--hold"], "repeat sets --hold itself, on every run"),
            (["--against=old"], "repeat sets --against itself, on every run"),
            (["--out=mine"], "repeat sets --out itself, on every run"),
        ]
        for args, message in cases:
            with self.subTest(args=args):
                with self.assertRaises(Refusal) as refused:
                    repeat(Build("debug"), args)
                self.assertEqual(str(refused.exception), message)


if __name__ == "__main__":
    unittest.main()
