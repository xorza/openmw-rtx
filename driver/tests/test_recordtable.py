import contextlib
import io
import json
import tempfile
import unittest
from pathlib import Path

from driver.main import main
from driver.record import VERSION, read_record
from driver.recordtable import FIGURES, compare, read_rows, run_row, table

MIB = 1 << 20


def _place(view: str, scale: int, *, system_says: bool = True) -> dict:
    """A place whose every figure is a different whole number of MiB times `scale`; one of a system that says
    nothing of its process or its machine where `system_says` is false."""
    spent_process = {"storageReadBytes": 9 * scale * MIB, "storageWrittenBytes": 10 * scale * MIB,
                     "majorFaults": 12 * scale, "livedSeconds": 1.5 * scale}
    host = {"anonymousResident": 3 * scale * MIB, "swapped": scale * MIB, "committedNotResident": None,
            "resident": 5 * scale * MIB}
    return {"view": view,
            "held": {"device": {"uses": {"frame": scale * MIB, "frameReserve": 100 * MIB, "essential": scale * MIB,
                                         "essentialGrowth": 50 * MIB, "content": scale * MIB}},
                     "host": host if system_says else None,
                     "machine": {"available": 7 * MIB, "fileCache": 6 * scale * MIB if system_says else None}},
            "spent": {"process": spent_process if system_says else None,
                      "device": {"bufferBytes": 2 * scale * MIB, "imageBytes": 5 * scale * MIB,
                                 "readBackBytes": 8 * scale * MIB},
                      "residency": {"bytesUploaded": 4 * scale * MIB, "bytesUploadedAgain": scale * MIB},
                      "store": {"readBytes": 11 * scale * MIB}}}


def _record(*places: dict, version: object = VERSION) -> str:
    return "\n".join([json.dumps({"header": {"record": version}}), *(json.dumps({"place": place}) for place in places)])


class RecordTableTest(unittest.TestCase):
    def test_a_place_is_its_figures_and_the_run_the_most_held_and_the_sum_spent(self):
        # vram 1 + 1 + 1 by use, what is kept for the frame and to grow left out; ram 3 + 1; staged 2 + 5.
        rows = read_rows(read_record(_record(_place("a", 1), _place("b", 2))), "a.jsonl")
        self.assertEqual(rows["a"], (3.0, 4.0, 5.0, 6.0, 7.0, 4.0, 1.0, 8.0, 9.0, 10.0, 11.0, 12.0, 1.5))
        self.assertEqual(rows["b"], (6.0, 8.0, 10.0, 12.0, 14.0, 8.0, 2.0, 16.0, 18.0, 20.0, 22.0, 24.0, 3.0))
        self.assertEqual(run_row(rows),
                         (6.0, 8.0, 10.0, 12.0, 21.0, 12.0, 3.0, 24.0, 27.0, 30.0, 33.0, 36.0, 4.5))
        self.assertEqual(len(rows["a"]), len(FIGURES))

    def test_what_a_system_did_not_say_is_nothing_and_never_nought(self):
        rows = read_rows(read_record(_record(_place("a", 1, system_says=False))), "a.jsonl")
        self.assertEqual(rows["a"], (3.0, None, None, None, 7.0, 4.0, 1.0, 8.0, None, None, 11.0, None, None))
        self.assertEqual(run_row(rows), rows["a"])
        # A system that keeps what is not resident committed states it under the other key: 3 + 2.
        committed = _place("a", 1)
        committed["held"]["host"] |= {"swapped": None, "committedNotResident": 2 * MIB}
        self.assertEqual(read_rows(read_record(_record(committed)), "a.jsonl")["a"][1], 5.0)

    def test_a_name_met_again_is_told_apart_by_its_count(self):
        rows = read_rows(read_record(_record(_place("a", 1), _place("a", 2), _place("a", 3))), "a.jsonl")
        self.assertEqual(list(rows), ["a", "a #2", "a #3"])
        self.assertEqual(rows["a #3"][0], 9.0)

    def test_the_table_is_a_place_a_line_and_the_run_under_them(self):
        rows = read_rows(read_record(_record(_place("seyda-neen", 1), _place("b", 1, system_says=False))), "a.jsonl")
        names = "".join(f" {figure.name:>10}" for figure in FIGURES)
        self.assertEqual(table(rows, run_row(rows), signed=False).splitlines(), [
            "            " + names,
            "  seyda-neen        3.0        4.0        5.0        6.0        7.0        4.0        1.0        8.0"
            "        9.0       10.0       11.0         12        1.5",
            "  b                 3.0          -          -          -        7.0        4.0        1.0        8.0"
            "          -          -       11.0          -          -",
            "  the run           3.0        4.0        5.0        6.0       14.0        8.0        2.0       16.0"
            "        9.0       10.0       22.0         12        1.5"])

    def test_against_another_record_each_figure_is_this_less_that_by_the_places_name(self):
        this = read_rows(read_record(_record(_place("a", 3), _place("only-here", 1))), "a.jsonl")
        that = read_rows(read_record(_record(_place("only-there", 1), _place("a", 1, system_says=False))), "b.jsonl")
        # a: 9 - 3 MiB of vram, and nothing where one side says nothing; the runs, whatever places each holds: vram
        # at most 9 - 3, staged (21 + 7) - (7 + 7), from storage (27 + 9) - 9, where the other's `a` says none.
        self.assertEqual(compare(this, that).splitlines(), [
            "         " + "".join(f" {figure.name:>10}" for figure in FIGURES),
            "  a             +6.0          -          -          -      +14.0       +8.0       +2.0      +16.0"
            "          -          -      +22.0          -          -",
            "  the run       +6.0       +8.0      +10.0      +12.0      +14.0       +8.0       +2.0      +16.0"
            "      +27.0      +30.0      +22.0        +36       +4.5",
            "  only in this record: only-here",
            "  only in the other: only-there"])

    def test_a_record_of_another_version_or_no_file_is_refused(self):
        with tempfile.TemporaryDirectory() as folder:
            old = Path(folder) / "old.jsonl"
            old.write_text(_record(_place("a", 1), version=1), encoding="utf-8")
            unversioned = Path(folder) / "unversioned.jsonl"
            unversioned.write_text('{"header": {}}\n', encoding="utf-8")
            for path, said in ((old, f"is a record of version 1, and this reads version {VERSION}"),
                               (unversioned, f"is a record of version 1, and this reads version {VERSION}"),
                               (Path(folder) / "absent.jsonl", "is no file")):
                err = io.StringIO()
                with self.subTest(path=path.name), contextlib.redirect_stderr(err):
                    self.assertEqual(main(["record", str(path)]), 2)
                    self.assertIn(said, err.getvalue())

    def test_the_verb_prints_the_table_the_difference_and_the_legend(self):
        with tempfile.TemporaryDirectory() as folder:
            this, that = Path(folder) / "this.jsonl", Path(folder) / "that.jsonl"
            this.write_text(_record(_place("a", 2)), encoding="utf-8")
            that.write_text(_record(_place("a", 1)), encoding="utf-8")
            out = io.StringIO()
            with contextlib.redirect_stdout(out):
                self.assertEqual(main(["record", str(this), f"--against={that}"]), 0)
            lines = out.getvalue().splitlines()
            self.assertEqual(lines[1].split(), ["a", "6.0", "8.0", "10.0", "12.0", "14.0", "8.0", "2.0", "16.0", "18.0",
                                                "20.0", "22.0", "24", "3.0"])
            self.assertEqual(lines[4], f"less {that.resolve()}:")
            self.assertEqual(lines[6].split(), ["a", "+3.0", "+4.0", "+5.0", "+6.0", "+7.0", "+4.0", "+1.0", "+8.0",
                                                "+9.0", "+10.0", "+11.0", "+12", "+1.5"])
            self.assertIn("- where the system said nothing.", lines[-1])


if __name__ == "__main__":
    unittest.main()
