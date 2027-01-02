import json
import tempfile
import unittest
from contextlib import redirect_stdout
from io import StringIO
from pathlib import Path

from driver.reads import describe, read_trace, reads_of
from driver.system import Refusal


def read(ts: float, row: int, at: int, size: int, name: str = "read") -> dict:
    return {"ph": "X", "cat": "call", "name": name, "ts": ts, "dur": 500.0, "tid": 7,
            "args": {"file": f"file {row}", "row": row, "at": at, "bytes": size}}


def trace_of(*events: dict, cut: bool = False) -> dict:
    return {"otherData": {"cut": cut}, "traceEvents": list(events)}


class ReadsTest(unittest.TestCase):
    def test_bytes_read_before_and_jumps_are_counted_by_file(self):
        # File 1, in the order its reads began: 0-100, 100-200 goes on, 300-400 jumps, 50-350 jumps and has read 150 and
        # 50 of its 300 before, and 350-400 goes on and has read all of its 50.
        events = [read(3, 1, 300, 100), read(1, 1, 0, 100), read(2, 1, 100, 100), read(4, 1, 50, 300),
                  read(5, 1, 350, 50)]
        # What is no read of a place in a file is none of it.
        others = [
            {"ph": "X", "cat": "call", "name": "open", "ts": 1, "dur": 9, "args": {"file": "file 1", "row": 1}},
            {"ph": "M", "name": "thread_name", "args": {"name": "main"}},
            {"ph": "X", "cat": "turn", "name": "read", "ts": 1, "dur": 9, "args": {}},
        ]
        files = reads_of(trace_of(*events, *others, read(1, 2, 0, 10, "read whole")))
        self.assertEqual([(f.name, f.reads, f.bytes, f.again, f.jumps, f.ms) for f in files],
                         [("file 1", 5, 650, 250, 2, 2.5), ("file 2", 1, 10, 0, 0, 0.5)])

    def test_the_rest_are_one_line(self):
        files = reads_of(trace_of(*(read(1, row, 0, 1 << 20) for row in range(22))))
        lines = describe(files)
        self.assertEqual(len(lines), 1 + 20 + 2)
        self.assertEqual(lines[-2], "      2.00       0.00        2        0        1.0  2 others")
        self.assertEqual(lines[-1], "     22.00       0.00       22        0       11.0  all")

    def test_a_folder_is_its_start_and_a_cut_one_says_so(self):
        with tempfile.TemporaryDirectory() as folder:
            with self.assertRaises(Refusal):
                read_trace([folder])
            Path(folder, "start.json").write_text(json.dumps(trace_of(read(1, 1, 0, 1), cut=True)))
            said = StringIO()
            with redirect_stdout(said):
                self.assertEqual(read_trace([folder]), 0)
            self.assertIn("written over the oldest", said.getvalue())
            self.assertIn("file 1", said.getvalue())
        with self.assertRaises(Refusal):
            read_trace([])
