import json
import subprocess
import tempfile
import unittest
from contextlib import redirect_stderr, redirect_stdout
from io import StringIO
from pathlib import Path
from typing import cast

from driver.build import Build
from driver.exitstatus import ExitStatus
from driver.main import parse
from driver.micro import Figure, figures, load, micro, moved, refuse_unlike, table
from driver.system import Refusal


def _run(name: str, time: float, unit: str = "us", **more: object) -> dict:
    return {"run_name": name, "run_type": "iteration", "real_time": time, "time_unit": unit, **more}


class FiguresTest(unittest.TestCase):
    def test_a_bench_is_the_median_of_its_runs_and_how_far_they_spread(self):
        # 3, 4 and 8 ms over four meshes an iteration: 750, 1000 and 2000 us a mesh.
        report = {"benchmarks": [
            _run("polygons", 8, "ms", per=4.0, label="aa bb"),
            _run("edit", 500, "ns"),
            _run("edit", 1000, "ns"),
            _run("polygons", 3, "ms", per=4.0, label="aa bb"),
            _run("polygons", 4, "ms", per=4.0, label="aa bb"),
            _run("edit", 750, "ns"),
            {**_run("polygons", 5, "ms"), "run_type": "aggregate"},
        ]}
        found = figures(report)
        self.assertEqual(found, {"polygons": Figure(1000, 1250, "aa", "bb"), "edit": Figure(0.75, 0.5)})
        self.assertEqual(list(found), ["edit", "polygons"])

    def test_a_bench_that_failed_is_refused_by_its_name(self):
        report = {"benchmarks": [_run("path", 0, error_occurred=True, error_message="no way")]}
        with self.assertRaisesRegex(Refusal, "path failed: no way"):
            figures(report)


class CompareTest(unittest.TestCase):
    def test_two_runs_given_different_tiles_are_refused_and_so_are_two_with_no_bench_in_common(self):
        with self.assertRaisesRegex(Refusal, "polygons was given another input"):
            refuse_unlike({"polygons": Figure(1, 0, "aa", "bb")}, {"polygons": Figure(1, 0, "ab", "bb")})
        with self.assertRaisesRegex(Refusal, "no bench is in both"):
            refuse_unlike({"polygons": Figure(1, 0)}, {"voxels": Figure(1, 0)})
        refuse_unlike({"polygons": Figure(1, 0, "aa", "bb")}, {"polygons": Figure(2, 0, "aa", "cc")})

    def test_a_line_tells_the_change_and_whether_the_output_is_the_same(self):
        before = {"polygons": Figure(6700, 40, "aa", "bb"), "voxels": Figure(100, 9, "aa", "bb"),
                  "gone": Figure(1, 0)}
        after = {"polygons": Figure(5360, 53.6, "aa", "bb"), "voxels": Figure(108, 2, "aa", "cc"),
                 "ray": Figure(2, 0.5)}
        self.assertEqual(table(after, before).splitlines(), [
            "polygons      6.700 ms ->     5.360 ms   -20.0%  spread   1.0%  output the same",
            "voxels      100.000 us ->   108.000 us    +8.0%  spread   1.9%  within the spread  OUTPUT MOVED",
            "ray           2.000 us  spread  25.0%  new",
            "gone      is not in this run",
        ])
        self.assertTrue(moved(before, after))
        self.assertFalse(moved(before, {"polygons": Figure(1, 0, "aa", "bb")}))


class _Bench:
    """A build whose one bench, once built, writes `report` where it is told to."""

    def __init__(self, report: dict):
        self.report = report
        self.built: list[str] = []

    def test_targets(self) -> list[str]:
        return ["components-tests", "openmw_nav_benchmark"]

    def build(self, targets: list[str]) -> None:
        self.built += targets

    def binary(self, name: str) -> Path:
        return Path(name)

    def run_here(self, command: list, **_options: object) -> subprocess.CompletedProcess:
        assert self.built == ["openmw_nav_benchmark"]
        out = next(arg for arg in map(str, command) if arg.startswith("--benchmark_out="))
        Path(out.removeprefix("--benchmark_out=")).write_text(json.dumps(self.report))
        return subprocess.CompletedProcess(command, 0)


class MicroTest(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.kept = Path(folder.name) / "before.json"

    def ask(self, report: dict, *args: str) -> int:
        with redirect_stdout(StringIO()), redirect_stderr(StringIO()):
            return micro(cast(Build, _Bench(report)), list(args))

    def test_a_run_kept_is_held_against_the_next_and_the_status_says_whether_its_output_moved(self):
        before = {"benchmarks": [_run("polygons", 4, label="aa bb"), _run("polygons", 6, label="aa bb")]}
        after = {"benchmarks": [_run("polygons", 4, label="aa cc")]}
        self.assertEqual(self.ask(before, "nav", f"--out={self.kept}"), ExitStatus.PASSED)
        self.assertEqual(load(self.kept), {"polygons": Figure(5, 2, "aa", "bb")})
        self.assertEqual(self.ask(before, "nav", f"--against={self.kept}"), ExitStatus.PASSED)
        self.assertEqual(self.ask(after, "nav", f"--against={self.kept}"), ExitStatus.DIFFERED)

    def test_a_line_that_measures_nothing_is_refused(self):
        report = {"benchmarks": []}
        self.kept.write_text("[]")
        for args, says in ((["path"], "no bench is called 'path': nav"), (["nav", "--runs=1"], "gives no spread"),
                           (["nav", f"--against={self.kept}"], "holds no run"), (["nav"], "matches no bench")):
            with self.subTest(args=args), self.assertRaisesRegex(Refusal, says):
                self.ask(report, *args)

    def test_a_debug_build_is_refused(self):
        with self.assertRaisesRegex(Refusal, "micro is made of the release flavour"):
            parse(["debug", "micro", "nav"])
