import contextlib
import io
import json
import tempfile
import unittest
from pathlib import Path

from driver.exitstatus import ExitStatus
from driver.main import main
from driver.navtable import figures
from driver.record import VERSION, read_record
from driver.recordtable import record


def _spread(count: int, total: float, p99: float, most: float) -> dict:
    return {"count": count, "sum": total, "median": 0.0, "p99": p99, "most": most}


def _header(**more: object) -> dict:
    return {"header": {"record": VERSION, "shared": ["kind", "cpus"], "build": "x", "kind": "build", "cpus": 16,
                       **more}}


def _build(seconds: float, digest: str = "ab", *, cpu: float | None = 600.0) -> dict:
    none = _spread(0, 0.0, 0.0, 0.0)
    return {"build": {"threads": 15, "seconds": seconds, "cpuSeconds": cpu, "storedBytes": 3 << 19, "digest": digest,
                      "placeMs": {"rooms": _spread(4, 40.0, 25.0, 30.0), "outdoors": none},
                      "polygons": {"ground": _spread(7, 70.0, 20.0, 30.0)}}}


def _text(*entries: dict) -> str:
    return "\n".join(json.dumps(entry) for entry in entries)


class NavTableTest(unittest.TestCase):
    def test_a_build_is_its_time_its_places_and_its_meshes(self):
        # 40 ms over 4 rooms; no place outdoors, and so no line of it; 1.5 MiB.
        self.assertEqual(figures(read_record(_text(_header(), _build(80.0)))), {
            "wall, s": 80.0, "processors, s": 600.0, "rooms, mean, ms": 10.0, "rooms, p99, ms": 25.0,
            "rooms, longest, ms": 30.0, "ground, meshes": 7, "stored, MiB": 1.5})
        self.assertNotIn("processors, s", figures(read_record(_text(_header(), _build(80.0, cpu=None)))))

    def test_questions_are_told_a_walker_and_a_question_a_line(self):
        asked = [{"questions": {"walker": "person", "asked": "edge", "us": _spread(2, 3.0, 2.5, 2.5)}},
                 {"questions": {"walker": "person", "asked": "across", "us": _spread(1, 9.0, 9.0, 9.0)}}]
        self.assertEqual(figures(read_record(_text(_header(kind="ask"), *asked))), {
            "person edge, mean, us": 1.5, "person edge, p99, us": 2.5, "person edge, longest, us": 2.5,
            "person across, mean, us": 9.0, "person across, p99, us": 9.0, "person across, longest, us": 9.0})


class NavRecordTest(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.folder = Path(folder.name)

    def ask(self, this: str, that: str | None = None) -> tuple[int, str]:
        (self.folder / "this").write_text(this)
        args = [str(self.folder / "this")]
        if that is not None:
            (self.folder / "that").write_text(that)
            args.append(f"--against={self.folder / 'that'}")
        out = io.StringIO()
        with contextlib.redirect_stdout(out):
            code = record(args)
        return code, out.getvalue()

    def test_a_record_against_another_tells_each_change_and_whether_the_tiles_are_the_same(self):
        code, said = self.ask(_text(_header(build="y"), _build(80.0)), _text(_header(), _build(100.0)))
        self.assertEqual(code, ExitStatus.PASSED)
        self.assertIn("wall, s                  100.00 ->        80.00   -20.0%", said)
        self.assertIn("ground, meshes                7 ->            7    +0.0%", said)
        self.assertTrue(said.endswith("the tiles built are the same\n"))
        code, said = self.ask(_text(_header(), _build(80.0, "cd")), _text(_header(), _build(100.0)))
        self.assertEqual(code, ExitStatus.DIFFERED)
        self.assertTrue(said.endswith("the tiles built are OTHERS\n"))

    def test_two_that_did_not_do_the_same_are_refused(self):
        with contextlib.redirect_stderr(io.StringIO()) as said, contextlib.redirect_stdout(io.StringIO()):
            self.assertEqual(self._main(_text(_header(cpus=2), _build(80.0)), _text(_header(), _build(80.0))),
                             ExitStatus.REFUSED)
            self.assertEqual(self._main(_text(_header(), _build(80.0)), _text({"header": {"record": VERSION}})),
                             ExitStatus.REFUSED)
        self.assertIn("different `cpus`, 2 against 16", said.getvalue())
        self.assertIn("one of the two records is a nav's", said.getvalue())

    def _main(self, this: str, that: str) -> int:
        (self.folder / "this").write_text(this)
        (self.folder / "that").write_text(that)
        return main(["record", str(self.folder / "this"), f"--against={self.folder / 'that'}"])
