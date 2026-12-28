"""What a run on another machine asks of that machine, whichever system it is: a build made to stand there, and the
harness's verb run of it. **One harness a host, and the kernel holds it to that**: `prepare` holds the host's lock while
it changes the build, and the run's own script while it runs, so no build changes under a run and no two share the
card or the clock. A lock on an open file goes with its last holder, so a run that dies leaves none behind."""

import subprocess
from collections.abc import Callable, Iterator
from contextlib import contextmanager
from dataclasses import dataclass, field
from pathlib import Path
from typing import Protocol

from driver import remoterun
from driver.build import Build
from driver.remoteended import Fetched, Lost, RemoteEnded, RunEnd
from driver.remoterun import RunFolder
from driver.system import Refusal

# How ssh and scp reach a host: no question asked, and a link that has answered nothing for a minute is lost, where
# without the asking a dropped one is waited on for good.
SSH = ("-o", "BatchMode=yes", "-o", "ConnectTimeout=20", "-o", "ServerAliveInterval=15", "-o", "ServerAliveCountMax=4")

# The status ssh ends with where it failed itself, whatever it was asked to run.
SSH_FAILED = 255

# The file beside the runs' folders whose lock is the host's.
LOCK = "lock"

# What a holder of the lock says once it has it (`held`).
HELD = "held"

# What a run says that found the host held, and ends REFUSED.
TAKEN = "remote: another run holds this host"


@dataclass
class RemoteLine:
    """A harness line for the other machine, its verb and its environment: its paths made absolute, with the files it
    writes and reads."""
    verb: str
    env: list[tuple[str, str]]
    args: list[str] = field(default_factory=list)
    outputs: list[Path] = field(default_factory=list)
    inputs: list[Path] = field(default_factory=list)


class RemoteHost(Protocol):
    def prepare(self, build: Build) -> None:
        """`build` made to stand on the host, under the host's lock, which is let go."""

    def run(self, build: Build, line: RemoteLine) -> RunEnd:
        """`line` run of the build `prepare` left there, and what it wrote brought back."""


@contextmanager
def held(command: list[str], host: str) -> Iterator[None]:
    """The host's lock held while the block runs, by `command`: one that takes it there, says `HELD` and waits for its
    input to end, so a desk that goes away lets go. Refused where another run has it, and after the block where the
    holder was gone before it ended, when what the block changed may have changed under a run."""
    with subprocess.Popen(command, stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True) as holder:
        assert holder.stdin is not None and holder.stdout is not None
        if holder.stdout.readline().strip() != HELD:
            holder.stdin.close()
            raise Refusal(f"remote: ssh reached no shell on {host}, as it says above" if holder.wait() == SSH_FAILED
                          else f"remote: another run holds {host}")
        yield
        if holder.poll() is not None:
            raise Refusal(f"remote: the link to {host} dropped while the build was copied there; run it again")


def settle(code: int | None, line: RemoteLine, files: RunFolder, host: str, fetch: Callable[[Path], Fetched],
           remove: Callable[[], int]) -> RunEnd:
    """What the run came to: `code`, the harness's status its `done` holds, with each output fetched and the run's
    folder cleared, or `Lost` where there is none, and nothing is fetched or cleared."""
    where = f"{files.folder} on {host}"
    if code is None:
        return Lost(where)
    ended = RemoteEnded(code, tuple((path, fetch(path)) for path in line.outputs))
    remoterun.clear(ended, where, remove)
    return ended
