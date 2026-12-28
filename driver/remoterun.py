"""A run's own folder on the other machine, which both hosts' runners keep alike: every path the line names stands in
it, under `files` by its place in the line and its own name, so the run writes nothing outside it and two paths of one
name stay apart. **It goes once what the run wrote is back**, and stays where a copy failed, as the one place left
that holds it. One no run waits on any longer, its wait run out or its driver stopped, goes at the start of a run a
day on (`STALE_S`), so the folders a host holds are the live runs' and the last day's."""

import uuid
from collections.abc import Callable
from dataclasses import dataclass
from pathlib import Path, PurePath
from typing import Generic, TypeVar

from driver.remoteended import RemoteEnded

# Where the runs' folders stand on the host, under the user's home, as the parts each system's path joins.
RUNS = (".cache", "omw-remote")

# How many hex digits name a run's folder, which is all a sweep removes of what stands beside it.
NAME_DIGITS = 12

# How old a run's folder is before a run sweeps it: well past a Windows run's wait limit, a Linux run's longest, a
# whole tour of the Repack's at about an hour, and the copy back after either, so no run still waits on one it takes.
STALE_S = 24 * 60 * 60

# The host's own spelling of a path.
HostPath = TypeVar("HostPath", bound=PurePath)


def new_name() -> str:
    """A run's folder's name, `NAME_DIGITS` hex digits."""
    return uuid.uuid4().hex[:NAME_DIGITS]


@dataclass(frozen=True)
class RunFolder(Generic[HostPath]):
    """A run's folder on the host, and the paths of this machine's that the line names, outputs and inputs."""
    folder: HostPath
    paths: tuple[Path, ...]

    @property
    def done(self) -> HostPath:
        """The file that says the run ended, by the harness's status in it: written last, and whole once it stands."""
        return self.folder / "done"

    def mapped(self, path: Path) -> HostPath:
        """Where `path`, one the line names, stands on the host."""
        return self.folder / "files" / str(self.paths.index(path)) / path.name

    def folders(self) -> list[HostPath]:
        """The folders made before the run, once each: its own and the one each path stands in, which the harness
        writes a file into as it finds it."""
        return list(dict.fromkeys([self.folder, *(self.mapped(path).parent for path in self.paths)]))

    def args(self, args: list[str]) -> list[str]:
        """`args`, a line `remote_line` made absolute, with each path it names as `--name=path` the host's."""
        named = {str(path): str(self.mapped(path)) for path in self.paths}
        mapped = []
        for word in args:
            name, equals, value = word.partition("=")
            mapped.append(f"{name}={named[value]}" if equals and value in named else word)
        return mapped


def clear(ended: RemoteEnded, where: str, remove: Callable[[], int]) -> None:
    """Removes the run's folder, `where` on the host, by `remove`, unless a copy back failed; says what stays."""
    if ended.lost():
        print(f"remote: what could not be brought back stays in {where} for a day", flush=True)
    elif remove() != 0:
        print(f"remote: {where} could not be removed; a run a day on sweeps it", flush=True)
