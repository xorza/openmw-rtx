"""Upstream's tree beside the fork's: `omw upstream-diff`, what the fork changed in it; `omw upstream-merge`, upstream's
master merged in; and `omw upstream-sides`, a merge's files as each side has them.

**Each reads upstream laid out as this tree is** (`_laid_out`): its C++ and CMake through the tree's formatter, its
files and names called what the fork calls them (`renames`), and without what the fork keeps deleted. Nine in ten lines
the fork changed in upstream's files are layout, and git tells any other moved file by its likeness to the one that
went, so of upstream as it is written git finds next to nothing moved."""

import contextlib
import os
import shutil
import subprocess
import sys
import tempfile
from dataclasses import dataclass, replace
from pathlib import Path

from driver import formatting, renames
from driver.system import (
    CMAKE_SOURCES,
    CXX_SOURCES,
    ROOT,
    UPSTREAM,
    Refusal,
    Switches,
    fetch_upstream,
    named_path,
    output,
    read_text,
    status,
)

# The paths a merge of upstream keeps deleted, a line each: a folder's ends in `/`.
KEPT_DELETED = Path(".github") / "kept-deleted.txt"

# Upstream at the merge base, laid out: a ref, so that any of git's tools compares with it.
LAID_OUT = "refs/omw/upstream-laid-out"
# Upstream's master, laid out, as the last merge took it: the name its side of a conflict's markers carries.
MERGED = "refs/omw/upstream-master-laid-out"

# How alike two files are for one to be the other moved. A wrong pair in a diff is read by a person; in a merge it would
# put upstream's edit into the wrong file, so a merge asks for the half git asks for by itself.
DIFF_LIKENESS = "30%"
MERGE_LIKENESS = "50%"


def _git(root: Path, *args: str | Path, **options) -> str:
    return output(["git", "-C", root, *args], **options)


def _names(listed: str) -> list[str]:
    """What a listing of git's holds, each ended by NUL."""
    return [name for name in listed.split("\0") if name]


def _merge_base(root: Path, ours: str, theirs: str) -> str:
    return _git(root, "merge-base", ours, theirs).strip()


def _laid_out(root: Path, commit: str) -> str:
    """**`commit`'s tree as the fork would have it**, as a commit on top of it: without what the fork keeps deleted,
    each file by the fork's name for it, and its sources laid out, line ends included. The same commit each time for the
    same tree and formatter."""
    with tempfile.TemporaryDirectory(prefix="omw-upstream-") as folder:
        scratch = Path(folder) / "tree"
        scratch.mkdir()
        env = {**os.environ, "GIT_INDEX_FILE": str(Path(folder) / "index"), "GIT_WORK_TREE": str(scratch),
               "GIT_DIR": _git(root, "rev-parse", "--absolute-git-dir").strip()}

        def git(*args: str | Path, **options) -> str:
            # Its modes are the index's: the formatter makes each file anew, as no program.
            return output(["git", "-c", "core.autocrlf=false", "-c", "core.fileMode=false", *args], cwd=scratch,
                          env=env, **options)

        git("read-tree", commit)
        if kept_deleted := read_text(root / KEPT_DELETED).splitlines():
            git("--literal-pathspecs", "rm", "--cached", "-r", "-f", "-q", "--ignore-unmatch", "--", *kept_deleted)
        moved: list[str] = []
        # Each entry is `<mode> <object> <stage>\t<path>`, and a mode of nought takes a path out.
        for entry in _names(git("ls-files", "-s", "-z")):
            described, name = entry.split("\t", 1)
            if (now := renames.path(name)) != name:
                moved += [f"0 {described.split(' ')[1]}\t{name}", f"{described}\t{now}"]
        git("update-index", "-z", "--index-info", input="".join(f"{entry}\0" for entry in moved))

        sources, cmake = (_names(git("ls-files", "-z", "--", *files)) for files in (CXX_SOURCES, CMAKE_SOURCES))
        listed = "".join(f"{name}\0" for name in [*sources, *cmake])
        git("checkout-index", "-z", "--stdin", input=listed)
        # What the formatter refuses stays as upstream wrote it, and is said beside the diff, not in it.
        with contextlib.redirect_stdout(sys.stderr):
            formatting.lay_out(scratch, sources, cmake)
        # Read back by the fork's rules for line ends.
        shutil.copy(root / ".gitattributes", scratch)
        git("update-index", "-z", "--stdin", input=listed)
        tree = git("write-tree").strip()
    nobody = {f"GIT_{who}_{what}": value for who in ("AUTHOR", "COMMITTER")
              for what, value in (("NAME", "omw"), ("EMAIL", "omw@localhost"), ("DATE", "@0 +0000"))}
    return _git(root, "commit-tree", "-p", commit, "-m", "Upstream, laid out as the fork is", tree,
                env={**os.environ, **nobody}).strip()


def _tree_names(root: Path, commit: str) -> frozenset[str]:
    return frozenset(_names(_git(root, "ls-tree", "-r", "-z", "--name-only", commit)))


def _moved(root: Path, likeness: str, *trees: str) -> dict[str, str]:
    """The files a tree has that another, or the working tree where one is given, has under another name, by their name
    in the first."""
    listed = _names(_git(root, "diff", "-z", "--name-status", "--diff-filter=R", "-l0", f"--find-renames={likeness}",
                         *trees))
    return dict(zip(listed[1::3], listed[2::3], strict=True))


def diff(args: list[str], root: Path = ROOT) -> int:
    """`omw upstream-diff [git diff's switches] [path...]`: the working tree against upstream at the merge base. **A
    file named is compared with what it was moved from**, which git by itself shows as new where only the one is
    named."""
    fetch_upstream(root)
    laid_out = _laid_out(root, _merge_base(root, "HEAD", UPSTREAM))
    _git(root, "update-ref", LAID_OUT, laid_out)

    switches = [arg for arg in args if arg.startswith("-") and arg != "--"]
    paths = []
    for named in (named_path(arg) for arg in args if not arg.startswith("-")):
        if not named.is_relative_to(root):
            raise Refusal(f"{named} is outside the tree")
        paths.append(renames.path(named.relative_to(root).as_posix()))
    if paths:
        def under(name: str, folder: str) -> bool:
            return folder == "." or name == folder or name.startswith(f"{folder}/")

        upstreams = _tree_names(root, laid_out)
        for path in paths:
            if not (root / path).exists() and not any(under(name, path) for name in upstreams):
                raise Refusal(f"{path} is neither in the tree nor among what the fork takes of upstream's")
        asked = tuple(paths)
        for pair in _moved(root, DIFF_LIKENESS, laid_out).items():
            if any(under(name, path) for name in pair for path in asked):
                paths += pair
    return status(subprocess.run(["git", "-C", root, "--literal-pathspecs", "diff", "-l0",
                                  f"--find-renames={DIFF_LIKENESS}", *switches, LAID_OUT, "--", *paths],
                                 check=False).returncode)


@dataclass(frozen=True)
class _Side:
    """One side of a merge: where it has the base's files that it moved, and all it has."""
    moved: dict[str, str]
    names: frozenset[str]

    @staticmethod
    def of(root: Path, base: str, commit: str) -> "_Side":
        return _Side(_moved(root, MERGE_LIKENESS, base, commit), _tree_names(root, commit))

    def find(self, name: str, base_name: str | None) -> str | None:
        """What the side calls the file a merge calls `name` and the base `base_name`."""
        if name in self.names:
            return name
        found = self.moved.get(base_name, base_name) if base_name is not None else None
        return found if found in self.names else None


@dataclass(frozen=True)
class _Merge:
    """A merge of upstream: the base and upstream laid out, and the fork's side as it is."""
    base: str
    fork: str
    upstream: str

    @staticmethod
    def of(root: Path, fork: str, upstream: str) -> "_Merge":
        return _Merge(_laid_out(root, _merge_base(root, fork, upstream)), fork, _laid_out(root, upstream))


def _write_sides(root: Path, merge: _Merge, names: list[str], folder: Path, merged: str | None = None) -> None:
    """Each of `names`, a merge's files, under `folder` as every side that has it does, `.base`, `.fork` and
    `.upstream`, whatever that side calls it; what upstream changed in it, `.upstream.diff`; and, of a merge made, what
    it changed in the fork's, `.merged.diff`."""
    base_names = _tree_names(root, merge.base)
    fork = _Side.of(root, merge.base, merge.fork)
    upstream = _Side.of(root, merge.base, merge.upstream)
    merged_names = _tree_names(root, merged) if merged is not None else frozenset()
    before = {new: old for side in (upstream, fork) for old, new in side.moved.items()}

    def write(suffix: str, *command: str) -> None:
        text = subprocess.run(["git", "-C", root, *command], check=True, capture_output=True).stdout
        file = folder / f"{name}{suffix}"
        file.parent.mkdir(parents=True, exist_ok=True)
        file.write_bytes(text)

    def write_diff(suffix: str, old: str, new: str) -> None:
        # The agents that read it have no shell to make one with.
        write(suffix, "-c", "core.quotePath=false", "diff", "--no-color", "--no-ext-diff", "--no-textconv", old, new)

    for name in names:
        base_name = name if name in base_names else before.get(name)
        fork_name, upstream_name = fork.find(name, base_name), upstream.find(name, base_name)
        for commit, of_side, suffix in ((merge.base, base_name, ".base"), (merge.fork, fork_name, ".fork"),
                                        (merge.upstream, upstream_name, ".upstream")):
            if of_side is not None:
                write(suffix, "cat-file", "blob", f"{commit}:{of_side}")
        if base_name is not None and upstream_name is not None:
            write_diff(".upstream.diff", f"{merge.base}:{base_name}", f"{merge.upstream}:{upstream_name}")
        if merged is not None and fork_name is not None and name in merged_names:
            write_diff(".merged.diff", f"{merge.fork}:{fork_name}", f"{merged}:{name}")


def merge(args: list[str], root: Path = ROOT) -> int:
    """`omw upstream-merge [--sides=<dir>]`: upstream's master merged into the branch checked out and left to be
    committed, as `git merge --no-commit` leaves one, the files with a conflict named. With `--sides`, each of those has
    its sides there (`_write_sides`).

    **Git merges upstream as laid out here, and the commit's parent is upstream's own.** So an edit of upstream's lands
    in the fork's layout and in the file the fork moved its own to, and conflicts only where both changed a line."""
    switches = Switches("upstream-merge", "upstream's master, merged into the branch checked out")
    switches.add_argument("--sides", type=named_path, metavar="<dir>")
    asked = switches.parse_args(args)
    if _git(root, "status", "--porcelain", "--untracked-files=no").strip() or _git_path(root, "MERGE_HEAD").exists():
        raise Refusal("upstream-merge starts from a clean tree: commit what stands, or end the merge under way")
    fetch_upstream(root)
    upstream = _git(root, "rev-parse", UPSTREAM).strip()
    if _merge_base(root, "HEAD", upstream) == upstream:
        print("the branch holds all of upstream's master")
        return 0
    merge = _Merge.of(root, "HEAD", upstream)
    _git(root, "update-ref", MERGED, merge.upstream)
    merge = replace(merge, upstream=MERGED)
    conflicted = _merge_trees(root, merge, upstream)
    if asked.sides is not None:
        _write_sides(root, merge, conflicted, asked.sides)
    print("\n".join([f"files left to resolve: {len(conflicted)}", *conflicted]))
    return 0


def _git_path(root: Path, name: str) -> Path:
    return root / _git(root, "rev-parse", "--git-path", name).strip()


def _merge_trees(root: Path, merge: _Merge, parent: str) -> list[str]:
    """The merge put into the index and the working tree, with `parent` for the second parent of its commit. The files
    with a conflict."""
    # Upstream's folders were split here and not moved, so a file it adds to one stays where it put it.
    # Every moved file is looked for, whatever limit a person's own settings put on a diff's.
    merged = subprocess.run(["git", "-C", root, "-c", "merge.directoryRenames=false", "-c", "merge.renameLimit=0",
                             "merge-tree", "--write-tree", "-z", "--no-messages", f"--merge-base={merge.base}",
                             f"-Xfind-renames={MERGE_LIKENESS}", merge.fork, merge.upstream],
                            capture_output=True, check=False)
    if merged.returncode not in (0, 1):
        raise Refusal(f"git could not merge upstream: {merged.stderr.decode(errors='replace').strip()}")
    # The tree, then each stage of a conflicted file as `git ls-files -s` has it.
    tree, *stages = _names(merged.stdout.decode(errors="surrogateescape"))
    conflicted = sorted({stage.split("\t", 1)[1] for stage in stages})

    _git(root, "update-index", "-q", "--refresh")
    _git(root, "read-tree", "-m", "-u", "HEAD", tree)
    if conflicted:
        nothing = "0" * len(tree)
        entries = [*(f"0 {nothing}\t{name}" for name in conflicted), *stages]
        subprocess.run(["git", "-C", root, "update-index", "-z", "--index-info"], check=True,
                       input="".join(f"{entry}\0" for entry in entries).encode(errors="surrogateescape"))
    branch = _git(root, "rev-parse", "--abbrev-ref", "HEAD").strip()
    _git_path(root, "MERGE_MODE").write_text("no-ff")
    _git_path(root, "MERGE_MSG").write_text(f"Merge upstream/master into {branch}\n")
    _git_path(root, "MERGE_HEAD").write_text(f"{parent}\n")
    return conflicted


def sides(args: list[str], root: Path = ROOT) -> int:
    """`omw upstream-sides --merge=<commit> --files=<list> <dir>`: the files a list names, a line each, as each side of
    a merge made has them, and what it made of them (`_write_sides`)."""
    switches = Switches("upstream-sides", "a merge of upstream's files, as each side has them")
    switches.add_argument("--merge", required=True, metavar="<commit>")
    switches.add_argument("--files", required=True, type=named_path, metavar="<list>")
    switches.add_argument("folder", type=named_path, metavar="<dir>")
    asked = switches.parse_args(args)
    names = [name for name in read_text(asked.files).splitlines() if name]
    _write_sides(root, _Merge.of(root, f"{asked.merge}^1", f"{asked.merge}^2"), names, asked.folder, asked.merge)
    return 0
