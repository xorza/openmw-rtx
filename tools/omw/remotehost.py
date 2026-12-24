"""What a run on another machine is told by, whichever system that machine is."""

from dataclasses import dataclass, field
from pathlib import Path

SSH = ("-o", "BatchMode=yes")


@dataclass
class RemoteLine:
    """A harness line for the other machine: its paths made absolute, with the files it writes and reads."""
    args: list[str]
    outputs: list[Path] = field(default_factory=list)
    inputs: list[Path] = field(default_factory=list)
