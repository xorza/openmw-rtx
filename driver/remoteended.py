"""What a run on another machine came to: the harness's status there, and what became of each file the line named, or
nothing known of it where the connection was lost first.
A copy that failed is the run's failure, since what stands here in its place is no output of this run."""

import enum
from collections.abc import Callable
from dataclasses import dataclass
from pathlib import Path

from driver.exitstatus import ExitStatus


class Fetched(enum.Enum):
    BROUGHT = enum.auto()   # there, and copied back
    ABSENT = enum.auto()    # the run wrote none: asked of the host, never read off the copy's status
    FAILED = enum.auto()    # there, and the copy failed; or the host could not be asked


def fetched(there: int, copy: Callable[[], int]) -> Fetched:
    """What became of an output, by the status the host answered whether it is there with — 0 there, 1 absent, any
    other the asking's own failure, ssh's 255 among them — and, where it is there, by `copy`'s."""
    if there == 1:
        return Fetched.ABSENT
    if there != 0:
        return Fetched.FAILED
    return Fetched.BROUGHT if copy() == 0 else Fetched.FAILED


NOTES = {
    Fetched.BROUGHT: "",
    Fetched.ABSENT: " was not written there",
    Fetched.FAILED: " could not be brought back",
}


@dataclass(frozen=True)
class RemoteEnded:
    """What a remote run came to: the harness's status there, and each output the line named."""
    status: int
    outputs: tuple[tuple[Path, Fetched], ...]

    def lost(self) -> bool:
        """Whether an output's copy failed, so what the run wrote stands there and nowhere else."""
        return any(became is Fetched.FAILED for _, became in self.outputs)

    def code(self) -> int:
        """`status`, or FAILED where it passed and an output's copy failed."""
        return ExitStatus.FAILED if self.status == ExitStatus.PASSED and self.lost() else self.status

    def said(self) -> str:
        """A line an output, and one more where the run passed there and fails here."""
        lines = [f"remote: {path}{NOTES[became]}" for path, became in self.outputs]
        if self.code() != self.status:
            lines.append("remote: the run passed there and fails here, for what it wrote and this machine lacks")
        return "\n".join(lines)


@dataclass(frozen=True)
class Lost:
    """The connection's end and not the run's, which may go on: nothing was fetched and nothing cleared."""
    folder: str

    def code(self) -> int:
        return ExitStatus.FAILED

    def said(self) -> str:
        return ("remote: the link dropped before the run said it ended, and it may still run there; what it writes "
                f"stands in {self.folder} for a day")


RunEnd = RemoteEnded | Lost


def remove_files(outputs: list[Path]) -> None:
    """Removes each of `outputs` that is a file here, **before the run**, as the harness removes the record it is
    about to write: a run that dies, or whose copy back fails, then leaves no file of the run before to be read as
    its own. **A folder is left**: the run writes into it what it names and no more, and removing one a line names
    would take whatever else stands in it."""
    for path in outputs:
        if path.is_file():
            path.unlink()
