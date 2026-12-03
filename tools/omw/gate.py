"""`omw gate`: everything a change owes before it is called done, in order of cost, stopping at the first failure.
In the debug flavour, which builds every program as CI's legs do. **Never beside a build or another gate**, or the
reading is about the machine."""

import unittest
from collections.abc import Callable

from omw import formatting, integration, lint, listing, spellings, testing, tidy
from omw.build import Build
from omw.repeat import repeat
from omw.system import ROOT, Refusal


def self_test() -> int:
    """The driver's own tests, which take a second."""
    tools = ROOT / "tools"
    suite = unittest.defaultTestLoader.discover(str(tools / "omw" / "tests"), top_level_dir=str(tools))
    return 0 if unittest.TextTestRunner(verbosity=0).run(suite).wasSuccessful() else 1


def _build(build: Build) -> int:
    build.build_default()
    return 0


def _release_compile(build: Build) -> int:
    """The release build too, every program: without its asserts the optimizer warns on paths the debug build
    never shows, and a tool only CI linked was a link error only CI found. **The programs and no test binary**:
    a target a test runs is no part of `all` (`cmake/Tests.cmake`), since nothing runs one in this flavour and
    they were 59% of a release compile's seconds (`docs/research/2026-11-13-gate-step-times.md`). A test that
    compiles or holds under `-DNDEBUG` otherwise than in the debug flavour is found by `omw release test`, which
    a release owes and no step here runs (`AGENTS.md`)."""
    Build("release").build(["all"])
    return 0


# **The steps, in the order `gate` runs them**: each a name, which `omw help` prints, and what it runs on the
# gate's build, nought where it passed. **The tests ahead of the release compile**: a minute against the minutes a
# change makes of the compile, so a red test says so before them. **Clang-tidy over every source after the tests**:
# it lints again only the sources a change reached (`tidycache`), which a header many read makes minutes.
STEPS: tuple[tuple[str, Callable[[Build], int]], ...] = (
    ("format check", lambda build: formatting.format_tree(["--check"])),
    ("spellings", lambda build: spellings.check()),
    ("lint (CI's other source checks)", lambda build: lint.lint([])),
    ("the driver's tests", lambda build: self_test()),
    ("build", _build),
    ("the listing check", listing.check),
    ("tests", lambda build: testing.test(build, [])),
    ("their timing", testing.timing),
    ("clang-tidy", lambda build: tidy.tidy(build, [])),
    ("the release compile", _release_compile),
    ("the integration tests", lambda build: integration.integration(build, [])),
    ("check", lambda build: build.harness("check").returncode),
    # The claims again at the farthest reach a player can choose (`[far]` in `files/rtx/benches.cfg`), which no
    # place of `[check]` stands at.
    ("check at the farthest reach", lambda build: build.harness("check", "--suite=far").returncode),
    ("repeat", lambda build: repeat(build, ["--pairs=1"])),
)
SUMMARY = ", ".join(name for name, _ in STEPS)


def gate(build: Build, args: list[str]) -> int:
    if args:
        raise Refusal("gate takes no arguments")
    for _, step in STEPS:
        if step(build) != 0:
            return 1
    print("gate: clean")
    return 0
