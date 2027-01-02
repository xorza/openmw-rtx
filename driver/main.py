"""The grammar of `omw`, and the one place a verb is sent to what does it."""

import subprocess
import sys
import textwrap
from collections.abc import Callable
from dataclasses import dataclass

from driver import (
    benchab,
    caches,
    crash,
    deps,
    depsset,
    formatting,
    game,
    gate,
    heap,
    inert,
    integration,
    kernels,
    lint,
    libraries,
    listing,
    micro,
    nav,
    navab,
    noise,
    package,
    perf,
    reads,
    recordtable,
    remote,
    repeat,
    testing,
    tidy,
    tour,
    upstream,
)
from driver.build import FLAVOURS, Build
from driver.system import CI, ROOT, Refusal, refuse_unsupported, status

USAGE = """\
omw [flavour] <verb> [args]: one grammar for every build, on the desk and in CI, on Linux and Windows.

  build [--without-device] [targets]
                               format the tree, except on CI, whose checks job checks it once;
                               configure where the presets changed, then build the harness, the game
                               and the tests the build has, those a box with no driver runs where
                               `--without-device` says so, or the targets named; then check that
                               every source the tree tracks is one the build compiles
  test [--without-device] [ctest args]
                               every suite through CTest, the crash matrix and the GPU binary among
                               them; `--without-device` leaves the GPU binary out
  test <binary> [gtest args]   one test binary, built and run alone, for a filter
  game [args]                  openmw on the newest quicksave
  setup <morrowind dir>        write the openmw.cfg a fresh box has none of
  repeat [--pairs=N] [bench args]
                               two runs of one binary walk one place and must agree
  kernels [--against=<file>]   one digest per shader and tuple of its constants; against an earlier
                               listing, which tuples moved
  kernels --liveness=<dir> [--kernel=<name>]
                               over the listings a run's --pipeline-code=<dir> wrote under Mesa's AMD
                               driver: each kernel's peak of vector registers and the loop that carries
                               the most untouched, or one kernel whole
  tidy [--fix] [--changed] [file...]
                               the set's clang-tidy under `.clang-tidy` over the sources of apps/ and
                               components/ the build compiles, those the working tree changed and their
                               includers, or those the files named are or are included by; --fix
                               applies the fixes, then formats the changed files as build does; a
                               source whose last run was clean and read nothing since changed is not
                               linted again
  integration [script args]    upstream's integration tests, which drive the game, on the example
                               suite at the revision its GitLab pipeline pins
  gate                         {gate}
  exec <command> [args]        a command in the build directory, under the flavour's environment
  archive [name]               the release archive into out/dist/, with its symbols: the release flavour,
                               on Linux in an AlmaLinux 8 container where the system is another
  micro <bench> [--filter=<regex>] [--runs=N] [--out=<file>] [--against=<file>]
                               one bench binary of the tree, built and run, `nav` for
                               openmw_nav_benchmark: each bench's median beside the spread of its runs,
                               and against an earlier run the change, and whether what it built is the
                               same: the release flavour
  profile [args]               the harness's CPU side under perf: the release flavour
  heap [args]                  the harness's heap under heaptrack, over a tour's first leg, in a cgroup
                               with a memory cap and with the hang watch off: the release flavour
  remote <host> [--env NAME=VALUE]... <verb> [args]
                               openmw-rtxtool's verb on another machine over SSH, under the environment
                               named, and the files the line names brought back. Linux: built where a
                               release is, copied to this tree's path there with the libraries it
                               lacks, run headless; a bench or noise run holds a SteamOS GPU clock at its
                               top. Windows: this commit built in the host's own clone, run in its
                               logged-on session by an interactive scheduled task
  info, scene, shot, view, bench, check, film, noise, tour, nav [args]
                               openmw-rtxtool's own verbs, from the build directory
  noise --ab=<switch>[=<a>,<b>] [--still] [--cut=N] [noise args]
                               one switch's A/B: the strafe and the walk legs, both sides in one
                               run a leg, the still leg with `--still`, a leg N frames after a cut
                               for each `--cut=N`, a distance of 0 leaving its leg out, and the
                               figures side by side
  nav [--parts=N] [--out=<dir>] [--against=<dir>] [nav args]
                               every pathgrid's edges asked in several processes, as many as the free memory
                               holds; --parts=1 to time the questions
  nav --ab[=<revision>] [--each=<label>:<args>] [--only=<steps>] [nav args]
                               the tree against an older revision, HEAD unless named: the edges, the walkers, the
                               meshes that moved and the times of a tile's build, on each content
  tour --each=<label>:<args> [--each=...] [--out=<dir>] [tour args]
                               a tour of each content one after another, a folder a content
                               under --out, and one table with the worst status
  bench --ab=<switch>[=<a>,<b>] [--legs=N] [bench args]
                               one switch's timing A/B: a warm-up leg, then N legs a side in turn
                               (5 unless named), each zone's and host row's median and p99 over
                               the legs beside the spread of their medians

  record <record> [--against=<record>]
                               what a run's record says of memory, of what crossed to the device and
                               of storage, a place a line and the run under them; against another
                               record, each figure's difference a place. Of a nav's nav.jsonl, how long
                               the tiles took to build or the questions to answer, and against another
                               whether the tiles are the same; no flavour
  reads <trace>                what a run's trace (--trace) says of its reads, a file a line: how many
                               bytes, how many of them again, and how often a read began elsewhere than
                               where the last one ended; of a folder, the start's; no flavour
  crash <dump> [symbols]       a player's crash dump or package, every thread named and lined,
                               against the symbols of the build that wrote it: a -symbols.zip or a
                               folder of one, the build folder, or the newest in out/dist/ that holds
                               them; no flavour
  format [--check] [file...]   the pinned clang-format over the tree's C++ and gersemi over its CMake,
                               or the files named: rewrites them, or with --check changes nothing and
                               says what it would; no flavour
  upstream-diff [git diff args] [path...]
                               what the fork changed in upstream's tree, that one laid out as this one is and
                               without what the fork keeps deleted, and a moved file beside what it was:
                               refs/omw/upstream-laid-out, for any of git's tools; no flavour
  upstream-merge [--sides=<dir>]
                               upstream's master merged through the same layout, so its edit lands in the
                               file the fork moved its own to, and left to be committed: names the files
                               with a conflict, and writes each side of them under --sides; no flavour
  upstream-sides --merge=<commit> --files=<list> <dir>
                               the files a list names as each side of such a merge has them, as
                               upstream.yml hands them to its review; no flavour
  lint [check...]              the checks CI's checks job runs besides the formatting, every one or
                               those named: names, pragmas, translations, driver, driver-tests,
                               workflows; no flavour
  translations [--purge]       the Qt programs' .ts files regenerated from their sources, as the lint
                               checks them; --purge drops the strings no source has; no flavour
  inert <file>                 a text an agent wrote, made safe to post, as upstream.yml posts a
                               merge's reports; no flavour
  bootstrap [--cached-tools]   the pinned dependency set, Windows' Vulkan loader and CMake into out/deps/;
                               with --cached-tools, the folders of the tools CI caches, one a line; no flavour
  deps-set [--digest]          the libraries vcpkg.json names, built static for this system and packed
                               under out/deps/sets/, Linux's in AlmaLinux 8; with --digest, the set's name
  caches --ref=<ref> --keep=<n> <prefix>...
                               the GitHub Actions caches on a ref whose keys begin with a prefix, each
                               family's newest n kept and the rest deleted, as CI holds them; no flavour
  help                         this page; no flavour

  flavour   directory       what it is
  debug     out/debug       -O2 -g1 with every assert: the everyday build, the default, CI's and the gate's
  release   out/release     -O3 -DNDEBUG, ThinLTO, line tables and frame pointers: the build a number is
                            quoted from and the archive is installed from
  asan      out/asan        debug under AddressSanitizer and UndefinedBehaviorSanitizer; Linux only
  tsan      out/tsan        debug under ThreadSanitizer; Linux only
"""
# The gate's steps, from the one place they are stated, wrapped to the column the verbs' words stand in.
USAGE = USAGE.replace("{gate}", textwrap.fill(gate.SUMMARY + " — stops at the first failure", width=100,
                                              initial_indent=" " * 31, subsequent_indent=" " * 31,
                                              break_on_hyphens=False).lstrip())


# The harness's own verbs, `sNames` in `apps/rtxtool/line/verbs.cpp`, which a test holds this to: a word
# that is none of these and none of the driver's is refused before anything is configured or built.
HARNESS_VERBS = ("info", "scene", "shot", "view", "bench", "check", "film", "noise", "tour", "nav")


def _harness(build: Build, verb: str, args: list[str]) -> int:
    """No `--validation` of the driver's own: each build's binary defaults to its flavour's layers."""
    return status(build.harness(verb, *args).returncode)


def _exec(build: Build, args: list[str]) -> int:
    if not args:
        raise Refusal("exec runs a command: `omw [flavour] exec <command> [args]`")
    return status(build.run_here(args).returncode)


def _remote(build: Build, args: list[str]) -> int:
    return remote.remote(build, args, HARNESS_VERBS)


def _build(build: Build, args: list[str]) -> int:
    """The files changed against `HEAD` formatted first, and not the whole tree, whose 4.6 s came to every build;
    not on CI, whose checks job checks the whole tree once. After the build, `listing.check`, and
    after a whole one `libraries.check`."""
    changed = [] if CI else formatting.changed_files()
    if changed and formatting.format_files(changed) != 0:
        return 1
    targets = [arg for arg in args if arg != "--without-device"]
    if targets:
        build.build(targets)
        return listing.check(build)
    build.build_default(without_device="--without-device" in args)
    return listing.check(build) or libraries.check(build)


@dataclass(frozen=True)
class Verb:
    run: Callable[[Build, list[str]], int]
    # The one flavour the verb is made of, where it has one.
    flavour: str | None = None


BUILD_VERBS = {
    "build": Verb(_build),
    "test": Verb(testing.test),
    "game": Verb(game.game),
    "setup": Verb(game.setup),
    "repeat": Verb(repeat.repeat),
    "kernels": Verb(kernels.kernels),
    "integration": Verb(integration.integration),
    "tidy": Verb(tidy.tidy),
    "gate": Verb(gate.gate, flavour="debug"),
    "exec": Verb(_exec),
    "archive": Verb(package.archive, flavour="release"),
    "micro": Verb(micro.micro, flavour="release"),
    "profile": Verb(perf.profile, flavour="release"),
    "heap": Verb(heap.heap, flavour="release"),
    "remote": Verb(_remote),
}


def _bootstrap(args: list[str]) -> int:
    if args == ["--cached-tools"]:
        for folder in deps.cached_tools():
            print(folder.relative_to(ROOT).as_posix())
        return 0
    if args:
        raise Refusal("bootstrap takes no arguments but --cached-tools")
    deps.bootstrap()
    return 0


def _help(args: list[str]) -> int:
    """Asked for, so printed where output goes and answered with success."""
    print(USAGE)
    return 0


# Verbs no build is configured for, so reading a dump fetches no dependency set and starts no MSVC.
BUILDLESS_VERBS: dict[str, Callable[[list[str]], int]] = {
    "help": _help,
    "record": recordtable.record,
    "reads": reads.read_trace,
    "crash": crash.read_crash,
    "format": formatting.format_tree,
    "upstream-diff": upstream.diff,
    "upstream-merge": upstream.merge,
    "upstream-sides": upstream.sides,
    "lint": lint.lint,
    "translations": lint.translations,
    "inert": inert.inert,
    "bootstrap": _bootstrap,
    "deps-set": depsset.deps_set,
    "caches": caches.caches,
}


@dataclass(frozen=True)
class Line:
    """A command line, parsed: the flavour, `None` for a verb that takes none, the verb, the rest."""
    flavour: str | None
    verb: str
    args: list[str]


def parse(argv: list[str]) -> Line:
    """**The flavour is a closed set of words**, so a first word that is one is the flavour, and left out it is
    debug or the one flavour a verb is made of. **The verb comes before the switches**, as the harness takes a
    leading dash for no verb, and **the flavour before the verb**, or `omw build release` builds a target."""
    flavour = argv[0] if argv and argv[0] in FLAVOURS else None
    rest = argv[1:] if flavour else argv
    if not rest:
        raise Refusal(USAGE)
    if rest[0] in ("help", "-h", "--help"):
        return Line(None, "help", [])
    verb, args = rest[0], rest[1:]
    if verb.startswith("-"):
        raise Refusal(f"name a verb before the switches: `omw {flavour or 'debug'} view {' '.join(rest)}`")
    late = args[0] if args and args[0] in FLAVOURS else None

    if verb in BUILDLESS_VERBS:
        if flavour is not None or late is not None:
            raise Refusal(f"{verb} is not made of a build, so it takes no flavour")
        return Line(None, verb, args)
    if verb not in BUILD_VERBS and verb not in HARNESS_VERBS:
        known = [*BUILD_VERBS, *HARNESS_VERBS, *BUILDLESS_VERBS]
        raise Refusal(f"no verb or flavour is called {verb!r}: {', '.join(known)}, or a flavour first")
    if late is not None:
        raise Refusal(f"the flavour comes before the verb: `omw {' '.join([late, verb, *args[1:]])}`")
    own = BUILD_VERBS[verb].flavour if verb in BUILD_VERBS else None
    if own is not None and flavour not in (None, own):
        raise Refusal(f"{verb} is made of the {own} flavour: `omw {verb}`")
    return Line(flavour or own or "debug", verb, args)


def dispatch(line: Line) -> int:
    if line.flavour is None:
        return BUILDLESS_VERBS[line.verb](line.args)
    build = Build(line.flavour)
    if line.verb in BUILD_VERBS:
        return BUILD_VERBS[line.verb].run(build, line.args)
    if line.verb == "noise" and noise.wants_ab(line.args):
        return noise.ab(build, line.args)
    if line.verb == "bench" and noise.wants_ab(line.args):
        return benchab.ab(build, line.args)
    if line.verb == "tour" and tour.wants_each(line.args):
        return tour.run(build, line.args)
    if line.verb == "nav" and navab.wants_ab(line.args):
        return navab.ab(build, line.args)
    if line.verb == "nav" and nav.wants_parts(line.args):
        return nav.run(build, line.args)
    return _harness(build, line.verb, line.args)


def main(argv: list[str]) -> int:
    try:
        refuse_unsupported()
        return dispatch(parse(argv))
    except Refusal as refusal:
        message = str(refusal)
        print(message if message == USAGE else f"omw: {message}", file=sys.stderr)
        return 2
    except subprocess.CalledProcessError as failed:
        command = failed.cmd if isinstance(failed.cmd, str) else " ".join(str(part) for part in failed.cmd)
        print(f"omw: `{command}` exited with {failed.returncode}", file=sys.stderr)
        # A captured command's reason is said nowhere else; one that wrote to the terminal has none here.
        reason = failed.stderr or ""
        if isinstance(reason, bytes):
            reason = reason.decode(errors="replace")
        if reason := reason.strip():
            print(reason, file=sys.stderr)
        return 1
    except KeyboardInterrupt:
        return 130
