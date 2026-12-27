"""**A comment's `` `Type::member` `` names a member the type has**, which no compiler reads: a member renamed or moved
to another type leaves every comment that cites it pointing at nothing, one in seventy of the fork's when the check was
written.

Read off the text and not a parse, so it errs to silence: a type is held to its own words where the
tree declares it, and a member is any word of a file that declares the type, whatever is defined of it elsewhere
(`Type::member` in code), and the same of its bases and of what it aliases. A name of a type the tree declares nowhere
is a library's, and stands."""

import re
from collections import defaultdict
from collections.abc import Iterable

# The folders whose comments are the fork's own.
FORK = (
    "apps/components_tests/myguirtx/", "apps/components_tests/rtx/", "apps/components_tests/rtxtool/",
    "apps/components_tests/rtxvulkan/", "apps/openmw/mwrender/rtx/", "apps/rtxbuild/", "apps/rtxtool/",
    "components/contentstore/", "components/crashcatcher/", "components/dlss/", "components/myguirtx/",
    "components/platform/", "components/rtx/", "components/rtxvulkan/",
)

# The namespaces of libraries, some of whose types share a name with one of the tree's.
LIBRARIES = {"MyGUI", "osg", "osgDB", "osgParticle", "osgUtil", "std"}

_COMMENT = re.compile(r"//[^\n]*|/\*.*?\*/", re.DOTALL)
_TYPE = re.compile(r"\b(?:struct|class|union|enum\s+class|enum)\s+(?:\[\[[^\]]*\]\]\s*)?(\w+)\s*(?:final\s*)?"
                   r"(?:<[^;{]*>)?\s*(:[^;{()]*)?\{")
_NAMESPACE = re.compile(r"\bnamespace\s+([\w:]+)\s*\{")
_ALIAS = re.compile(r"\busing\s+(\w+)\s*=\s*([^;]*)")
# The member looked ahead at, as in `Rtx::Queue::take` it is the next one's scope.
_QUALIFIED = re.compile(r"\b(\w+)(?:<[^<>;]*>)?::(?=~?(\w+))")
_WORD = re.compile(r"\w+")
_CITED = re.compile(r"`((?:\w+::)+~?\w+)(?:\([^`]*\))?`")


class Declarations:
    """What the code of `sources`, by name and text, declares: each type's and namespace's files, the names a type
    builds on, and the members named of it by qualification."""

    def __init__(self, sources: dict[str, str]) -> None:
        self._words: dict[str, set[str]] = {}
        self._declared: defaultdict[str, set[str]] = defaultdict(set)
        self._builds_on: defaultdict[str, set[str]] = defaultdict(set)
        self._qualified: defaultdict[str, set[str]] = defaultdict(set)
        for name, text in sources.items():
            code = _COMMENT.sub("", text)
            self._words[name] = set(_WORD.findall(code))
            for declared, bases in _TYPE.findall(code):
                self._declared[declared].add(name)
                self._builds_on[declared].update(_WORD.findall(bases))
            for path in _NAMESPACE.findall(code):
                for part in path.split("::"):
                    self._declared[part].add(name)
            for alias, aliased in _ALIAS.findall(code):
                self._builds_on[alias].update(_WORD.findall(aliased))
            for scope, member in _QUALIFIED.findall(code):
                self._qualified[scope].add(member)

    def declares(self, scope: str) -> bool:
        return scope in self._declared

    def has(self, scope: str, member: str) -> bool:
        """Whether `member` is one of `scope`'s, of a base's or of what it aliases, each asked once."""
        asked: set[str] = set()
        waiting = [scope]
        while waiting:
            at = waiting.pop()
            if at in asked:
                continue
            asked.add(at)
            if member in self._qualified.get(at, ()):
                return True
            if any(member in self._words[name] for name in self._declared.get(at, ())):
                return True
            waiting += (base for base in self._builds_on.get(at, ()) if base in self._declared)
        return False


def misnamed_members(sources: dict[str, str], held: Iterable[str]) -> list[str]:
    """Each `` `Type::member` `` in a line comment of the files `held` that names no member of a type `sources`
    declares."""
    declarations = Declarations(sources)
    found = []
    for name in held:
        for number, line in enumerate(sources[name].splitlines(), 1):
            _, _, comment = line.partition("//")
            for cited in _CITED.findall(comment):
                *scopes, member = cited.replace("~", "").split("::")
                if scopes[0] in LIBRARIES or not declarations.declares(scopes[-1]):
                    continue
                if not declarations.has(scopes[-1], member):
                    found.append(f"{name}:{number}: `{cited}` names no member of {scopes[-1]}")
    return found
