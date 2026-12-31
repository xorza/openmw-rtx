"""`omw lint [check...]`: the checks CI runs besides the formatting, run by the gate through the same code: upstream's
file names and Qt translations, the one spelling of a general name, every header's `#pragma once`, the members the
fork's comments cite, the fork's lint of the driver, the driver's own tests and the audit of the workflows. CI's
`checks` job runs all but the translations, which take the vcpkg set's Qt and so run in a leg that holds the set.

**Ruff, mypy and zizmor are the driver's own** (`deps`), fetched at the versions and digests `pins.py` names and
never installed: one of each on every desk and CI, and no part of a check is whatever an index serves that day."""

import filecmp
import re
import shutil
import subprocess
import tempfile
import unittest
from collections.abc import Callable
from pathlib import Path

from driver import deps, docnames, normalize
from driver.system import CXX_SOURCES, OUT, ROOT, SYSTEMS, Refusal, fork_files, read_text, report, working_tree_files
from driver.upstream import KEPT_DELETED

NAMED = re.compile(r"/[a-z0-9]+\.(cpp|hpp|h)$")


def misnamed(names: list[str]) -> list[str]:
    """Each source of `names` upstream's convention refuses: lower case and digits alone, in a folder."""
    return [f"{name}: a source is named in lower case and digits alone" for name in names if not NAMED.search(name)]


def _names() -> list[str]:
    """Upstream's rule for the names of sources (`misnamed`)."""
    return misnamed(working_tree_files(*CXX_SOURCES))


# What `components/common` puts in the root namespace, a line of its headers each.
_BARE = re.compile(r"^using Common::(\w+);$", re.MULTILINE)
_LONG = re.compile(r"\bCommon::(\w+)")
_COMMON = "components/common/"


def spelled_long(sources: dict[str, str]) -> list[str]:
    """Each line of `sources`, by name and text, that spells a type with `Common::` where `components/common` gives it
    without: one spelling a type (`docs/architecture.md`, "What is general is `components/common`")."""
    bare = {name for source, text in sources.items() if source.startswith(_COMMON) for name in _BARE.findall(text)}
    return [f"{source}:{number}: `Common::{name}` is spelled `{name}`"
            for source, text in sources.items() if not source.startswith(_COMMON)
            for number, line in enumerate(text.splitlines(), 1) for name in _LONG.findall(line) if name in bare]


# Upstream's namespace and folder of whatever had no other, and the folders whose `Misc::` is the script compiler's own.
_MISC = re.compile(r"(?<![\w:])(?:::)?(Misc::\w+)|^(namespace Misc\b)", re.MULTILINE)
_MISC_FOLDER = "components/misc/"
_COMPILERS = ("components/compiler/", "apps/openmw/mwscript/")


def unhomed(sources: dict[str, str]) -> list[str]:
    """Each file and line of `sources`, by name and text, that stands on upstream's `misc`, which the fork parted by
    subject: what `renames` has no row for, as a merge brings a new one."""
    found = []
    for name, text in sources.items():
        if name.startswith(_MISC_FOLDER):
            found.append(f"{name}: the fork has no `misc`; give it a home and a row in driver/renames.py")
        code = "".join(span.text if span.code else re.sub(r"[^\n]", " ", span.text) for span in normalize.spans(text))
        named = [] if name.startswith(_COMPILERS) else [
            (match.start(), match.group(1) or match.group(2)) for match in _MISC.finditer(code)]
        named += [(match.start(), match.group("path")) for match in normalize.INCLUDE.finditer(text)
                  if match.group("path").startswith(_MISC_FOLDER)]
        found += [f"{name}:{text.count(chr(10), 0, at) + 1}: `{what}` has no row in driver/renames.py"
                  for at, what in sorted(named)]
    return found


def _general() -> list[str]:
    """Every source of apps/ and components/ held to `spelled_long` and `unhomed`."""
    sources = {name: read_text(ROOT / name) for name in working_tree_files(*CXX_SOURCES)
               if name.startswith(("apps/", "components/"))}
    return spelled_long(sources) + unhomed(sources)


DIRECTIVE = re.compile(r"^\s*#")


def unguarded(headers: dict[str, str]) -> list[str]:
    """Each header of `headers`, by name and text, whose first directive is not `#pragma once`: the tree's one
    spelling of a guard, which `.clang-tidy` lets stand."""
    found = []
    for name, text in headers.items():
        first = next((line.strip() for line in text.splitlines() if DIRECTIVE.match(line)), None)
        if first != "#pragma once":
            found.append(f"{name}: a header opens with `#pragma once`, not {first or 'no directive'}")
    return found


def _pragmas() -> list[str]:
    """Every header of apps/ and components/ guarded once (`unguarded`), but GLSL's, which keep the guards `portable.h`
    says GLSL needs."""
    names = working_tree_files("apps/*.hpp", "apps/*.h", "components/*.hpp", "components/*.h")
    return unguarded({name: read_text(ROOT / name) for name in names if not name.startswith(normalize.GLSL_HEADERS)})


# What GLSL is written in besides the headers it shares.
GLSL_SOURCES = ("*.glsl", "*.comp", "*.vert", "*.frag", "*.rgen", "*.rchit", "*.rahit", "*.rmiss")


def _doc_names() -> list[str]:
    """Every member a comment of the fork's cites, by its type (`docnames.misnamed_members`)."""
    names = [name for name in working_tree_files(*CXX_SOURCES, *GLSL_SOURCES)
             if name.startswith(("apps/", "components/"))]
    return docnames.misnamed_members({name: read_text(ROOT / name) for name in names},
                                     [name for name in names if name in fork_files()])


# The sources each set of translations is read out of.
TRANSLATIONS = (
    (["apps/wizard"], "wizard_*.ts"),
    (["apps/launcher"], "launcher_*.ts"),
    (["components/contentselector", "components/process"], "components_*.ts"),
)


def _lupdate() -> str:
    """**Qt's `lupdate` of the vcpkg set**, the Qt whose `lrelease` the build compiles the same `.ts` files with
    (`qt_add_lrelease`): another Qt's can write a file differently and flag one the build reads as it stands."""
    return str(deps.set_tool("Qt6/bin", "lupdate"))


def _regenerate(lupdate: str, sources: list[str], ts_files: list[Path], purge: bool) -> None:
    """lupdate over `sources` into `ts_files`, as both the check and `omw translations` run it; `purge` drops the
    strings no source has."""
    subprocess.run([lupdate, "-silent", "-locations", "none", *(["-no-obsolete"] if purge else []), *sources,
                    "-ts", *map(str, ts_files)], cwd=ROOT, check=True)


def _translations() -> list[str]:
    """The translations regenerated from their sources do not change, **on copies**, so a tree with other changes
    still passes."""
    lupdate = _lupdate()
    found = []
    with tempfile.TemporaryDirectory(prefix="omw-lint-") as scratch:
        for sources, pattern in TRANSLATIONS:
            originals = sorted((ROOT / "files" / "lang").glob(pattern))
            copies = [Path(scratch) / original.name for original in originals]
            for original, copy in zip(originals, copies, strict=True):
                shutil.copyfile(original, copy)
            _regenerate(lupdate, sources, copies, purge=False)
            found += [f"{original.relative_to(ROOT).as_posix()}: out of date with its sources; run "
                      "`omw translations`" for original, copy in zip(originals, copies, strict=True)
                      if not filecmp.cmp(original, copy, shallow=False)]
    return found


def translations(args: list[str]) -> int:
    """`omw translations [--purge]`: the `.ts` files regenerated in place, the strings no source has kept as
    obsolete, or with `--purge` dropped."""
    if args not in ([], ["--purge"]):
        raise Refusal("translations takes `--purge` or nothing")
    lupdate = _lupdate()
    for sources, pattern in TRANSLATIONS:
        _regenerate(lupdate, sources, sorted((ROOT / "files" / "lang").glob(pattern)), purge=bool(args))
    return 0


def _ran(what: str, command: list[str]) -> list[str]:
    """A tool that prints its own findings: nothing where it passed, and a line that names it, `what`, where it did
    not. By its name and not its command, which for a tool run as a module is a line of Python."""
    code = subprocess.run(command, cwd=ROOT, check=False).returncode
    return [] if code == 0 else [f"{what} exited with {code}"]


def _driver() -> list[str]:
    """Ruff by `ruff.toml`, which an editor reads too, and mypy, against the oldest Python `omw` supports. **Mypy
    once for each system the driver builds on**, with `WINDOWS` a constant to it, so each system's branches are
    checked against that system's `os`, and with a cache of that system's own: one cache between the two had each
    run check again what the other left."""
    found = _ran("ruff", [str(deps.ruff()), "check", "--config", "driver/ruff.toml", "driver", "omw"])
    mypy = deps.mypy()
    for platform in SYSTEMS:
        windows = "true" if platform == "win32" else "false"
        found += _ran(f"mypy for {platform}",
                      [*mypy, "--python-version", "3.11", "--platform", platform, f"--always-{windows}", "WINDOWS",
                       "--cache-dir", str(OUT / "mypy" / platform), "-p", "driver"])
    return found


def _driver_tests() -> list[str]:
    """The driver's own tests, in this process, which take a second: the one statement of how they run, for the
    gate and for CI."""
    suite = unittest.defaultTestLoader.discover(str(ROOT / "driver" / "tests"), top_level_dir=str(ROOT))
    passed = unittest.TextTestRunner(verbosity=0).run(suite).wasSuccessful()
    return [] if passed else ["the driver's tests failed"]


# The image every Linux build runs in, pinned by digest in one place: the release base's `FROM`.
RELEASE_BASE_FILE = Path("env") / "release-base.Dockerfile"


# The note that says which of the fork's deletions a merge of upstream keeps (`KEPT_DELETED`).
UPSTREAM_NOTE = Path(".notes") / "UPSTREAM.md"


def _workflows() -> list[str]:
    """zizmor, offline, every workflow's container the release base's image, what runs once an agent has edited the
    tree, the paths a merge keeps deleted, and those that start a dependency set: a finding is a failure."""
    audited = _ran("zizmor", [str(deps.zizmor()), "--offline", "."])
    return _containers(ROOT) + _agents(ROOT) + _kept_deleted(ROOT) + _set_paths(ROOT) + audited


def _kept_deleted(root: Path) -> list[str]:
    """**A path a merge keeps deleted is one the tree has not got, and every path the note calls kept deleted is
    listed.** The workflow hands each line to `git rm` as it stands, so a line is one path, once, and nothing else;
    a path listed that the tree holds is one the next merge of upstream would delete. The note says it of the
    backticked paths in a parenthesis that ends `, kept deleted)`."""
    name = KEPT_DELETED.as_posix()
    lines = read_text(root / KEPT_DELETED).splitlines()
    found = []
    for number, line in enumerate(lines, 1):
        if not line or line != line.strip():
            found.append(f"{name}:{number}: a line is one path and nothing else")
        elif line in lines[:number - 1]:
            found.append(f"{name}:{number}: {line} is listed twice")
        elif (root / line).exists():
            found.append(f"{name}:{number}: {line} is in the tree, and the next merge of upstream would delete it")

    def listed(path: str) -> bool:
        return any(path == line or (line.endswith("/") and path.startswith(line)) for line in lines)

    note = " ".join(read_text(root / UPSTREAM_NOTE).split())
    for said in re.findall(r"\(([^()]*), kept deleted\)", note):
        found += [f"{UPSTREAM_NOTE.as_posix()}: {path} is called kept deleted, and {name} does not list it"
                  for path in re.findall(r"`([^`]+)`", said) if not listed(path)]
    return found


# The workflow that builds and publishes a dependency set.
SETS_WORKFLOW = Path(".github") / "workflows" / "deps.yml"


def _set_paths(root: Path) -> list[str]:
    """**A push that moves an input of the dependency set starts the workflow that publishes it**: each of
    `deps.SET_INPUTS` is a path it is started by, a git pathspec's `*`, which crosses folders, spelled `**`."""
    lines = read_text(root / SETS_WORKFLOW).splitlines()
    at = next((index for index, line in enumerate(lines) if line.strip() == "paths:"), len(lines))
    paths = set()
    for line in lines[at + 1:]:
        if not line.strip().startswith("- "):
            break
        paths.add(line.strip().removeprefix("- ").strip("'\""))
    return [f"{SETS_WORKFLOW.as_posix()}: a push of {wanted}, an input of the set, does not start it"
            for wanted in (name.replace("*", "**") for name in deps.SET_INPUTS) if wanted not in paths]


def _containers(root: Path) -> list[str]:
    """**Each `container:` a workflow names is the release base's image, digest and all**, so CI builds on the
    image a desk's container does: the name beside it, or `image:` in the mapping under it. One chosen by an
    expression is held where the matrix names it."""
    base = re.search(r"^FROM\s+(\S+)", read_text(root / RELEASE_BASE_FILE), re.MULTILINE)
    assert base is not None, f"{RELEASE_BASE_FILE} names no image"
    image = base.group(1)
    found = []
    for workflow in sorted((root / ".github" / "workflows").glob("*.yml")):
        mapping = None  # the column of the `container:` whose mapping the line stands in
        for number, line in enumerate(read_text(workflow).splitlines(), 1):
            if not line.strip() or line.lstrip().startswith("#"):
                continue
            named = re.match(r"(\s*(?:-\s+)?)(container|image):\s*([^\s#]*)", line)
            column = len(named[1]) if named else len(line) - len(line.lstrip())
            if mapping is not None and column <= mapping:
                mapping = None
            if named is None or (named[2] == "image" and mapping is None):
                continue
            if named[2] == "container" and not named[3]:
                mapping = column
            elif not named[3].startswith("${{") and named[3].strip("'\"") != image:
                found.append(f"{workflow.relative_to(root).as_posix()}:{number}: container {named[3]} "
                             f"is not {RELEASE_BASE_FILE.as_posix()}'s {image}")
    return found


# A composite action of the repository's own, as a step names it.
_OWN_ACTION = re.compile(r"uses:\s*\$/\.github/actions/([\w-]+)")
# What runs a program out of the working tree: the driver.
_RUNS_THE_TREE = re.compile(r"\bomw\b")


def _jobs(text: str) -> dict[str, list[tuple[int, str]]]:
    """A workflow's jobs by name, each the numbered lines under it that are no comment."""
    jobs: dict[str, list[tuple[int, str]]] = {}
    lines = [(number, line) for number, line in enumerate(text.splitlines(), 1)
             if line.strip() and not line.lstrip().startswith("#")]
    at = next((index for index, (_, line) in enumerate(lines) if line.rstrip() == "jobs:"), len(lines))
    name, indent = "", None
    for number, line in lines[at + 1:]:
        column = len(line) - len(line.lstrip())
        if column == 0:
            break
        indent = indent or column
        if column == indent:
            name = line.strip().rstrip(":")
            jobs[name] = []
        else:
            jobs[name].append((number, line))
    return jobs


def _agents(root: Path) -> list[str]:
    """**Nothing of the tree runs in a job once its agent has edited it, and no secret is named in the job that runs
    it after**: the agent's job was handed its credential, and an edit to the driver would run beside it. So a job
    does not run `omw` after its `agent` step, by itself or through an action, and a job that lays the
    tree out (`laid-out`) names no secret."""
    found = []
    for workflow in sorted((root / ".github" / "workflows").glob("*.yml")):
        where = workflow.relative_to(root).as_posix()
        for job, lines in _jobs(read_text(workflow)).items():
            used = [(index, action[1]) for index, (_, line) in enumerate(lines)
                    if (action := _OWN_ACTION.search(line))]
            if any(action == "laid-out" for _, action in used):
                found += [f"{where}:{number}: {job} lays out a tree an agent edited, and names a secret"
                          for number, line in lines if "secrets." in line]
            caged = next((index for index, action in used if action == "agent"), None)
            if caged is None:
                continue
            # The agent's own step, whose prompt may name anything, ends where the next step begins, at the dash of
            # its own, which stands left of `uses:` on its line or on one before it.
            column = lines[caged][1].index("uses:")
            step = next(line[:line.index("- ") + 2] for _, line in reversed(lines[:caged + 1])
                        if re.match(r"\s*- ", line) and line.index("- ") < column)
            after = next((index for index in range(caged + 1, len(lines)) if lines[index][1].startswith(step)),
                         len(lines))
            for number, line in lines[after:]:
                action = _OWN_ACTION.search(line)
                runs = line if action is None else "\n".join(
                    said for said in read_text(root / ".github" / "actions" / action[1] / "action.yml").splitlines()
                    if not said.lstrip().startswith("#"))
                if _RUNS_THE_TREE.search(runs):
                    found.append(f"{where}:{number}: {job} runs the tree its agent edited")
    return found


CHECKS: dict[str, Callable[[], list[str]]] = {
    "names": _names,
    "general": _general,
    "pragmas": _pragmas,
    "doc-names": _doc_names,
    "translations": _translations,
    "driver": _driver,
    "driver-tests": _driver_tests,
    "workflows": _workflows,
}


def lint(args: list[str]) -> int:
    """The checks named, or every one, each run whatever the one before found and its findings printed as it
    ends."""
    unknown = [name for name in args if name not in CHECKS]
    if unknown:
        raise Refusal(f"no check is called {', '.join(unknown)}: {', '.join(CHECKS)}")
    statuses = [report(CHECKS[name]()) for name in args or list(CHECKS)]
    return max(statuses, default=0)
