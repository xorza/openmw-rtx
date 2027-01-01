import subprocess
import tempfile
import threading
import unittest
from contextlib import redirect_stderr, redirect_stdout
from io import StringIO
from pathlib import Path
from typing import cast

from driver.build import Build
from driver.exitstatus import ExitStatus
from driver.nav import BEGUN, PART_BYTES, parts_for, run, wants_parts
from driver.system import Refusal


class PartsTest(unittest.TestCase):
    def test_only_a_run_over_every_place_is_shared_out(self):
        for line in ([], ["--out=a", "--against=b"], ["--parts=2"], ["--content=Tribunal.esm"]):
            self.assertTrue(wants_parts(line), line)
        for one in ("--walkers", "--tiles=x", "--build", "--cell=Balmora", "--part=1/2", "--join=x", "--help"):
            self.assertFalse(wants_parts(["--out=a", one]), one)

    def test_the_free_memory_says_how_many_and_eight_are_the_most(self):
        for available, parts in ((0, 1), (2 * PART_BYTES - 1, 1), (2 * PART_BYTES, 2), (8 * PART_BYTES, 8),
                                 (99 * PART_BYTES, 8)):
            self.assertEqual(parts_for(available), parts, available)


class _Harness:
    """A build whose parts end as `ends` says, by their number, and whose join finds a difference."""

    def __init__(self, folder: Path, ends: dict[int, int]):
        self.dir = folder
        self.ends = ends
        self.lines: list[tuple[str, ...]] = []
        self.lock = threading.Lock()

        self.builds = 0

    def harness_line(self, verb: str, *args: str) -> list[str]:
        self.builds += 1
        return [verb, *args]

    def run_here(self, command: list[str], **options) -> subprocess.CompletedProcess:
        with self.lock:
            self.lines.append(tuple(command))
        part = next((arg for arg in command if arg.startswith("--part=")), None)
        if part is None:
            return subprocess.CompletedProcess(command, ExitStatus.DIFFERED)
        options["stdout"].write("said\n")
        number = int(part[len("--part=")])
        begun = self.dir / "nav-parts" / "1" / BEGUN
        if number == 1 and number not in self.ends:
            begun.parent.mkdir()
            begun.touch()
        elif number != 1 and not begun.is_file():
            raise AssertionError("a part started before the first had the tiles prepared")
        return subprocess.CompletedProcess(command, self.ends.get(number, 0))


class RunTest(unittest.TestCase):
    def ask(self, ends: dict[int, int], *args: str) -> tuple[int, list[tuple[str, ...]], str, Path]:
        with tempfile.TemporaryDirectory() as folder, redirect_stdout(StringIO()), \
                redirect_stderr(StringIO()) as complained:
            built = _Harness(Path(folder), ends)
            status = run(cast(Build, built), list(args))
            self.assertEqual(built.builds, 1, "the parts start together, and a build beside another is refused")
            return status, built.lines, complained.getvalue(), Path(folder)

    def test_each_part_asks_its_share_and_the_join_gives_the_verdict(self):
        status, lines, _, folder = self.ask({}, "--parts=2", "--content=a.esm", "--out=o", "--against=b")
        parts = folder / "nav-parts"
        self.assertEqual(status, ExitStatus.DIFFERED)
        self.assertEqual(sorted(lines[:2]), [
            ("nav", "--content=a.esm", "--cpus=all", "--part=1/2", f"--out={parts / '1'}"),
            ("nav", "--content=a.esm", "--cpus=all", "--part=2/2", f"--out={parts / '2'}")])
        self.assertEqual(lines[2:], [
            ("nav", "--content=a.esm", f"--join={parts / '1'}", f"--join={parts / '2'}", "--out=o", "--against=b")])

    def test_one_part_is_the_harness_itself(self):
        for args, line in ((["--parts=1"], ("nav",)),
                           (["--parts=1", "--cpus", "2", "--out", "o"], ("nav", "--cpus=2", "--out=o"))):
            self.assertEqual(self.ask({}, *args)[1], [line])

    def test_a_part_that_failed_is_named_and_nothing_is_joined(self):
        status, lines, complained, _ = self.ask({2: -11}, "--parts=3")
        self.assertEqual(status, ExitStatus.FAILED)
        self.assertEqual(len(lines), 3)
        self.assertIn("part 2 ended -11", complained)
        self.assertIn("said", complained)

    def test_a_first_part_that_failed_starts_no_other(self):
        status, lines, complained, _ = self.ask({1: 1}, "--parts=3", "--cpus", "2")
        self.assertEqual(status, ExitStatus.FAILED)
        self.assertEqual([line[1:3] for line in lines], [("--cpus=2", "--part=1/3")])
        self.assertIn("part 1 ended 1", complained)

    def test_no_part_is_refused(self):
        with self.assertRaises(Refusal):
            self.ask({}, "--parts=0")


if __name__ == "__main__":
    unittest.main()
