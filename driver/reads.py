"""`omw reads <trace>`: what the harness's trace (`--trace`) says of the reads, a file a line: how often it was read,
how many bytes, how many of those it had read before, and how many reads began elsewhere than where the last one of the
file ended. Of a folder, its `start.json`."""

import json
from dataclasses import dataclass, field
from pathlib import Path

from driver.system import Refusal, named_path, read_text

MIB = float(1 << 20)
SHOWN = 20


@dataclass
class FileReads:
    name: str
    reads: int = 0
    bytes: int = 0
    again: int = 0
    jumps: int = 0
    ms: float = 0.0

    # Apart and in order, each from its first byte to the one past its last.
    _known: list[tuple[int, int]] = field(default_factory=list)
    _end: int | None = None

    def add(self, at: int, size: int, ms: float) -> None:
        self.reads += 1
        self.bytes += size
        self.ms += ms
        if self._end is not None and at != self._end:
            self.jumps += 1
        self._end = at + size

        first, last = at, at + size
        apart = []
        for begin, end in self._known:
            if end < at or begin > at + size:
                apart.append((begin, end))
                continue
            self.again += max(0, min(end, at + size) - max(begin, at))
            first, last = min(first, begin), max(last, end)
        self._known = sorted([*apart, (first, last)])


def reads_of(trace: dict) -> list[FileReads]:
    """Every file `trace` holds a read of, the most bytes first. By the order the reads began in, whatever thread made
    them, as that is the order the drive is asked in."""
    calls = [event for event in trace["traceEvents"]
             if event.get("cat") == "call" and event["name"].startswith("read") and "at" in event["args"]]
    files: dict[int, FileReads] = {}
    for event in sorted(calls, key=lambda event: event["ts"]):
        args = event["args"]
        file = files.setdefault(args["row"], FileReads(args["file"]))
        file.add(args["at"], args.get("bytes", 0), event["dur"] / 1000.0)
    return sorted(files.values(), key=lambda file: (-file.bytes, file.name))


def describe(files: list[FileReads]) -> list[str]:
    lines = [f"{'MiB':>10} {'again':>10} {'reads':>8} {'jumps':>8} {'ms':>10}  file"]

    def line(name: str, of: list[FileReads]) -> str:
        return (f"{sum(f.bytes for f in of) / MIB:10.2f} {sum(f.again for f in of) / MIB:10.2f} "
                f"{sum(f.reads for f in of):8} {sum(f.jumps for f in of):8} {sum(f.ms for f in of):10.1f}  {name}")

    lines += [line(file.name, [file]) for file in files[:SHOWN]]
    if len(files) > SHOWN:
        lines.append(line(f"{len(files) - SHOWN} others", files[SHOWN:]))
    lines.append(line("all", files))
    return lines


def read_trace(args: list[str]) -> int:
    if len(args) != 1:
        raise Refusal("reads takes one trace: a file that --trace wrote, or its folder")
    path: Path = named_path(args[0])
    if path.is_dir():
        path /= "start.json"
    if not path.is_file():
        raise Refusal(f"{path} is no trace")
    trace = json.loads(read_text(path))
    if trace["otherData"]["cut"]:
        print("The log had written over the oldest: what is here is the end of it.")
    print("\n".join(describe(reads_of(trace))))
    return 0
