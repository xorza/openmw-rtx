"""No library of the ray tracer calls into one it does not depend on, asked of the archives the build made: a symbol
an archive leaves undefined, and that a library of the graph defines, is defined within what it depends on. Neither
other check of the graph sees this: a call through a declaration of the caller's own includes nothing, and lld reads
the archives in any order, so it links (`cmake/RtxLibraries.cmake`, which writes the graph as `rtxlibraries.txt`).
Not on Windows, whose toolchain has no `nm`: the graph and the sources are the same there."""

from dataclasses import dataclass
from pathlib import Path

from driver.build import Build
from driver.system import WINDOWS, Refusal, output, read_text, report

# The types `nm` gives a symbol defined once: text, data, read-only and zeroed data, and absolute. A weak one, an
# inline function's or a template's, stands in every archive that used it and says nothing of who owns it.
_OWNED = frozenset("TDRBSGA")


@dataclass(frozen=True)
class Library:
    archive: str  # empty for headers alone, objects and a program
    depends: tuple[str, ...]


def graph(text: str) -> dict[str, Library]:
    """`rtxlibraries.txt` by target: `target;folder;archive;dependency…` a line."""
    libraries = {}
    for line in text.splitlines():
        target, _, archive, *depends = line.split(";")
        libraries[target] = Library(archive, tuple(depends))
    return libraries


def within(libraries: dict[str, Library], target: str) -> set[str]:
    """What `target` may call: itself and all it depends on, however far down."""
    reached: set[str] = set()
    waiting = [target]
    while waiting:
        at = waiting.pop()
        if at not in reached:
            reached.add(at)
            waiting += libraries[at].depends
    return reached


def symbols(listing: str) -> tuple[set[str], set[str]]:
    """What an archive defines as its own and what it leaves undefined, from `nm --format=posix`: a line a symbol,
    `name type value size`, under a line an object, `archive[object]:`."""
    owned, undefined = set(), set()
    for line in listing.splitlines():
        words = line.split()
        if len(words) < 2 or line.endswith(":"):
            continue
        if words[1] == "U":
            undefined.add(words[0])
        elif words[1] in _OWNED:
            owned.add(words[0])
    return owned, undefined - owned


def upward_calls(libraries: dict[str, Library], listings: dict[str, str]) -> list[str]:
    """The symbols an archive of `listings`, by target, takes from a library it does not depend on."""
    read = {target: symbols(listing) for target, listing in listings.items()}
    owners: dict[str, set[str]] = {}
    for target, (owned, _) in read.items():
        for name in owned:
            owners.setdefault(name, set()).add(target)
    found = []
    for target, (_, undefined) in read.items():
        allowed = within(libraries, target)
        for name in undefined:
            defining = owners.get(name)
            if defining and not defining & allowed:
                found.append(f"{target}: calls {name} of {' and '.join(sorted(defining))}, which it does not depend on")
    return sorted(found)


def check(build: Build) -> int:
    if WINDOWS:
        return 0
    libraries = graph(read_text(build.dir / "rtxlibraries.txt"))
    archives = {target: library.archive for target, library in libraries.items() if library.archive}
    unbuilt = [archive for archive in archives.values() if not Path(archive).is_file()]
    if unbuilt or not archives:
        raise Refusal(f"the {build.flavour} build is not whole, so its libraries cannot be read: "
                      f"{', '.join(unbuilt) or 'its graph names no archive'}")
    nm = build.cached("CMAKE_NM")
    return report(upward_calls(libraries, {
        target: output([nm, "--extern-only", "--format=posix", "--quiet", archive])
        for target, archive in archives.items()}))
