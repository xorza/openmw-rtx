"""What the tests of several modules stand up alike."""

import shutil
import tempfile
import unittest
from pathlib import Path

from driver.build import Build


def temporary_build(case: unittest.TestCase, flavour: str = "release") -> Build:
    """A build of `flavour` whose directory is a folder of the test's own, removed after it."""
    build = Build(flavour)
    build.dir = Path(tempfile.mkdtemp())
    case.addCleanup(shutil.rmtree, build.dir)
    return build


def write_cache(build: Build, *lines: str) -> None:
    """`build`'s CMake cache, holding `lines` and nothing else."""
    (build.dir / "CMakeCache.txt").write_text("".join(line + "\n" for line in lines))


class Asked(Exception):
    """The harness line a verb asked a build for, which ends the verb before it runs anything."""


class AskedBuild:
    """A build that builds nothing and answers the first harness line asked of it by raising it."""

    def __init__(self, folder: Path):
        self.dir = folder

    def harness_line(self, verb: str, *args: str | Path) -> list[str | Path]:
        raise Asked(verb, *(str(arg) for arg in args))
