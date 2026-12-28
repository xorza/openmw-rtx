import json
import subprocess
import tempfile
import unittest
from contextlib import redirect_stderr, redirect_stdout
from io import StringIO
from pathlib import Path
from typing import cast

from driver.benchab import Gathered, Plan, Row, ab, gather, plan, read_rows, refuse_unlike, table
from driver.build import Build
from driver.noise import Side
from driver.record import VERSION, Record
from driver.system import Refusal


def _record(view: str, trace: tuple[float, float], frame: tuple[float, float]) -> Record:
    return Record({}, ({"view": view, "frameMs": {"median": frame[0], "p99": frame[1]},
                        "gpuMs": {"trace": {"times": {"median": trace[0], "p99": trace[1]}}}},), None)


class PlanTest(unittest.TestCase):
    def test_a_switch_is_its_two_sides_over_five_legs(self):
        self.assertEqual(plan(["--ab=variants", "--views=x"]),
                         Plan((Side("on", "--variants=true"), Side("off", "--variants=false")), 5, None,
                              ("--views=x",)))
        self.assertEqual(plan(["--ab=upscale=quality,off", "--legs=3", "--out=/tmp/ab"]).legs, 3)

    def test_a_relative_out_is_made_absolute_for_the_harness_that_runs_from_the_build(self):
        self.assertEqual(plan(["--ab=variants", "--out=ab"]).out, Path.cwd() / "ab")

    def test_a_line_that_gives_no_spread_or_names_its_own_record_is_refused(self):
        with self.assertRaises(Refusal):
            plan(["--ab=variants", "--legs=1"])
        with self.assertRaises(Refusal):
            plan(["--ab=variants", "--json=x.json"])


class FiguresTest(unittest.TestCase):
    def test_a_legs_record_is_read_by_place_and_row(self):
        self.assertEqual(read_rows(_record("v", (1.0, 2.0), (6.0, 9.0))),
                         {"v": {"cpu frame": (6.0, 9.0), "trace": (1.0, 2.0)}})

    def test_a_side_is_the_median_of_its_legs_and_the_spread_of_their_medians(self):
        legs = [read_rows(_record("v", (median, median + 1.0), (6.0, 9.0))) for median in (1.0, 1.4, 1.1)]
        # The medians 1.0, 1.4 and 1.1: their median 1.1, their spread 0.4; the p99s' median 2.1.
        row = gather(legs).rows["v"]["trace"]
        self.assertAlmostEqual(row.median, 1.1)
        self.assertAlmostEqual(row.spread, 0.4)
        self.assertAlmostEqual(row.p99, 2.1)

    def test_an_even_count_of_legs_takes_the_lower_of_the_middle_two(self):
        legs = [read_rows(_record("v", (median, median + 2.0), (6.0, 9.0))) for median in (1.4, 1.0, 1.1, 1.2)]
        # The medians 1.0, 1.1, 1.2 and 1.4: the middle two are 1.1 and 1.2, and 1.1 is one a leg measured where
        # their mean 1.15 is none. The p99s 3.0, 3.1, 3.2 and 3.4 likewise come to 3.1.
        row = gather(legs).rows["v"]["trace"]
        self.assertEqual(row.median, 1.1)
        self.assertEqual(row.p99, 3.1)
        self.assertAlmostEqual(row.spread, 0.4)

    def test_a_row_one_leg_lacks_is_left_out(self):
        whole = read_rows(_record("v", (1.0, 2.0), (6.0, 9.0)))
        lacking = {"v": {"cpu frame": (6.0, 9.0)}}
        # Whichever leg lacks it, the first among them.
        for legs in ([whole, lacking], [lacking, whole]):
            gathered = gather(legs)
            self.assertEqual(set(gathered.rows["v"]), {"cpu frame"})
            self.assertEqual(gathered.partial, {"v": ["trace"]})
        self.assertEqual(gather([whole, whole]).partial, {})

    def test_a_change_inside_either_spread_says_so(self):
        sides = (Side("on", "--variants=true"), Side("off", "--variants=false"))
        first = Gathered({"v": {"trace": Row(1.0, 2.0, 0.05), "bloom": Row(0.5, 0.6, 0.01)}}, {})
        second = Gathered({"v": {"trace": Row(1.2, 2.2, 0.04), "bloom": Row(0.51, 0.6, 0.02)}}, {})
        lines = table(sides, first, second).splitlines()
        self.assertEqual(lines[0], "--variants=true against --variants=false, ms")
        self.assertTrue(lines[3].startswith("    trace ") and lines[3].endswith("2.200"), lines[3])
        self.assertIn("+0.200", lines[3])
        self.assertTrue(lines[4].startswith("    bloom ") and lines[4].endswith("within the spread"), lines[4])

    def test_a_row_one_side_alone_has_stands_with_its_figures_and_one_some_legs_met_is_named(self):
        sides = (Side("on", "--x=true"), Side("off", "--x=false"))
        first = Gathered({"v": {"trace": Row(1.0, 2.0, 0.0), "old": Row(0.25, 0.5, 0.125)}, "a": {}},
                         {"v": ["bloom", "sky"]})
        second = Gathered({"v": {"trace": Row(1.0, 2.0, 0.0), "new": Row(3.0, 4.0, 0.5), "sky": Row(9.0, 9.0, 0.0)},
                           "b": {"trace": Row(1.5, 1.75, 0.0)}}, {})
        rows = [line.split() for line in table(sides, first, second).splitlines()]
        heading = ["on", "median", "off", "median", "change", "spreads", "on", "p99", "off", "p99"]
        self.assertEqual(rows[1:], [
            ["v"], heading,
            ["new", "-", "3.000", "-", "0.500", "-", "4.000", "on", "off", "alone"],
            ["trace", "1.000", "1.000", "+0.000", "0.000", "0.000", "2.000", "2.000", "within", "the", "spread"],
            ["old", "0.250", "-", "0.125", "-", "0.500", "-", "on", "on", "alone"],
            ["left", "out,", "met", "on", "some", "of", "on's", "legs", "alone:", "bloom,", "sky"],
            ["a"], heading,
            ["b"], heading,
            ["trace", "-", "1.500", "-", "0.000", "-", "1.750", "on", "off", "alone"],
        ])


_SIDES = (Side("on", "--variants=true"), Side("off", "--variants=false"))
_ON = {"record": VERSION, "shared": ["asserts", "validation", "session", "device", "content", "hugePageShare"],
       "asserts": False, "validation": False, "session": None, "device": "card a", "content": ["Morrowind.esm"],
       "hugePageShare": 0.0, "variants": True}
_OFF = _ON | {"variants": False}


class PremiseTest(unittest.TestCase):
    def test_legs_that_ran_under_one_premise_are_compared(self):
        cases = {
            "one leg a side": ([_ON], [_OFF]),
            "a side yet to run": ([_ON], []),
            "nothing read": ([], []),
            "the switch's own field differs between the sides": ([_ON, _ON], [_OFF, _OFF]),
            "huge pages stood on every leg, by different shares":
                ([_ON | {"hugePageShare": 0.4}, _ON | {"hugePageShare": 0.9}],
                 [_OFF | {"hugePageShare": 0.7}]),
            "a system that does not say its huge pages":
                ([_ON | {"hugePageShare": None}], [_OFF | {"hugePageShare": None}]),
        }
        for name, (first, second) in cases.items():
            with self.subTest(name):
                refuse_unlike(_SIDES, (first, second))

    def test_a_leg_under_another_premise_is_refused_by_its_name(self):
        cases = {
            "a side's second leg in a remote session":
                ([_ON, _ON | {"session": "rdp"}], [_OFF], "on-2 ran under another `session` than on-1"),
            "a side's third leg with huge pages standing":
                ([_ON], [_OFF, _OFF, _OFF | {"hugePageShare": 0.5}],
                 "off-3 ran under another `huge pages` than off-1"),
            "a side's legs that differ in any field at all":
                ([_ON, _ON | {"upscale": "quality"}], [_OFF],
                 "on-2 ran under another `upscale` than on-1"),
            "a field one leg's header lacks":
                ([_ON | {"maps": "shipped"}, _ON], [_OFF], "on-2 ran under another `maps` than on-1"),
            "the sides differ in asserts":
                ([_ON], [_OFF | {"asserts": True}], "on and off ran under different `asserts`"),
            "the sides differ in validation":
                ([_ON | {"validation": True}], [_OFF], "on and off ran under different `validation`"),
            "the sides differ in session":
                ([_ON], [_OFF | {"session": "rdp"}], "on and off ran under different `session`"),
            "the sides ran on two cards":
                ([_ON], [_OFF | {"device": "card b"}], "on and off ran under different `device`, 'card a' against"),
            "the sides ran two contents":
                ([_ON], [_OFF | {"content": []}], "on and off ran under different `content`"),
            "huge pages stood on one side alone":
                ([_ON | {"hugePageShare": 0.25}], [_OFF], "on and off ran under different `huge pages`"),
        }
        for name, (first, second, said) in cases.items():
            with self.subTest(name), self.assertRaises(Refusal) as refused:
                refuse_unlike(_SIDES, (first, second))
            self.assertIn(said, str(refused.exception), name)


class _Harness:
    """A build whose harness writes a record wherever a leg asks for one, its trace a tenth slower on the second
    side; it keeps every line it was run with."""

    def __init__(self, session_on_leg: int | None = None, status: int = 0, version: int = VERSION):
        self.version = version
        self.lines: list[tuple[str, ...]] = []
        self.session_on_leg = session_on_leg
        self.status = status

    def build_harness(self) -> None:
        pass

    def harness(self, verb: str, *args: str, **options) -> subprocess.CompletedProcess:
        self.lines.append((verb, *args))
        record = next((arg.removeprefix("--json=") for arg in args if arg.startswith("--json=")), None)
        if record:
            trace = 1.1 if "--variants=false" in args else 1.0
            written = _record("v", (trace, trace + 1.0), (6.0, 9.0))
            header = {"record": self.version, "shared": ["session"],
                      "session": "rdp" if len(self.lines) == self.session_on_leg else None}
            Path(record).write_text(json.dumps({"header": header}) + "\n"
                                    + "".join(json.dumps({"place": place}) + "\n" for place in written.places))
        return subprocess.CompletedProcess([verb, *args], self.status)


class AbTest(unittest.TestCase):
    def test_a_leg_that_did_not_pass_ends_the_run_in_its_own_class(self):
        # A refused line stays a refusal; a difference, a failure and a signal are a leg that failed.
        for status, expected in ((2, 2), (1, 1), (3, 1), (-9, 1)):
            with self.subTest(status=status), tempfile.TemporaryDirectory() as out, redirect_stdout(StringIO()), \
                    redirect_stderr(StringIO()) as said:
                built = _Harness(status=status)
                self.assertEqual(ab(cast(Build, built), ["--ab=variants", "--views=v", f"--out={out}"]), expected)
                self.assertEqual(len(built.lines), 1, "no leg runs after the warm-up that failed")
                self.assertIn(f"the leg failed with status {status}", said.getvalue())

    def test_the_sides_take_turns_after_a_warmup(self):
        built = _Harness()
        with tempfile.TemporaryDirectory() as out, redirect_stdout(StringIO()) as printed:
            self.assertEqual(ab(cast(Build, built), ["--ab=variants", "--legs=2", "--views=v", f"--out={out}"]), 0)
        sides = [next(arg for arg in line if arg.startswith("--variants=")) for line in built.lines]
        self.assertEqual(sides, ["--variants=true", "--variants=true", "--variants=false", "--variants=true",
                                 "--variants=false"])
        self.assertNotIn("--json", " ".join(built.lines[0]), "the warm-up keeps no record")
        self.assertIn("+0.100", printed.getvalue())

    def test_a_record_of_another_version_ends_the_run(self):
        built = _Harness(version=VERSION - 1)
        with tempfile.TemporaryDirectory() as out, redirect_stdout(StringIO()), self.assertRaises(Refusal) as refused:
            ab(cast(Build, built), ["--ab=variants", "--views=v", f"--out={out}"])
        self.assertIn(f"is a record of version {VERSION - 1}, and this reads version {VERSION}", str(refused.exception))
        self.assertEqual(len(built.lines), 2, "the warm-up and the first leg")

    def test_a_leg_under_another_premise_ends_the_run_where_it_is_read(self):
        # The warm-up is the first line, so the fourth is the first side's second leg.
        built = _Harness(session_on_leg=4)
        with tempfile.TemporaryDirectory() as out, redirect_stdout(StringIO()), self.assertRaises(Refusal) as refused:
            ab(cast(Build, built), ["--ab=variants", "--legs=3", "--views=v", f"--out={out}"])
        self.assertIn("on-2 ran under another `session` than on-1", str(refused.exception))
        self.assertEqual(len(built.lines), 4, "no leg runs after the one refused")
