"""`omw format [--check] [file...]`: the working tree's C++ through the tree's spellings (`normalize`) and the pinned
clang-format, and its CMake through the pinned gersemi, rewritten, or with `--check` every difference reported. A tree
of upstream's is laid out the same way (`upstream`)."""

import subprocess
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

from driver import deps, normalize
from driver.system import CMAKE_SOURCES, CXX_SOURCES, ROOT, Refusal, jobs, output, tree_paths, working_tree_files


def format_tree(args: list[str]) -> int:
    """**Rewrites unless asked to check**, as `cargo fmt` does: the files named, or the whole tree."""
    check = "--check" in args
    named = [arg for arg in args if arg != "--check"]
    if any(arg.startswith("-") for arg in named):
        raise Refusal("format takes `--check` and the files to format, or nothing")
    return format_files(tree_paths(named) if named else None, check)


def format_files(named: list[str] | None, check: bool = False) -> int:
    """Every C++ source and CMake file of the working tree, or those of them in `named`, paths from the root, so a
    caller can hand over every file it changed."""
    sources = working_tree_files(*CXX_SOURCES)
    cmake = working_tree_files(*CMAKE_SOURCES)
    if named is not None:
        wanted = set(named)
        sources = [source for source in sources if source in wanted]
        cmake = [file for file in cmake if file in wanted]
    return 1 if lay_out(ROOT, sources, cmake, check) else 0


def lay_out(root: Path, sources: list[str], cmake: list[str], check: bool = False) -> int:
    """`sources` and `cmake`, paths from `root`, laid out as this tree's are, wherever `root` stands. How many steps
    failed; a file one refuses stays as it was, and so does a link, which would have what it points to rewritten, in the
    tree or out of it. **In batches of 64** on every core: 8.5 s a file at a time, 1 s so."""
    sources, cmake = ([name for name in names if not (root / name).is_symlink()] for names in (sources, cmake))
    failed = _normalize(root, sources, check)
    mode = ["--dry-run", "-Werror"] if check else ["-i"]
    clang_format = [str(deps.clang_format()), f"--style=file:{ROOT / '.clang-format'}", *mode]
    batches = [sources[at:at + 64] for at in range(0, len(sources), 64)]

    def formatted(batch: list[str]) -> int:
        return subprocess.run([*clang_format, *batch], cwd=root, check=False).returncode

    with ThreadPoolExecutor(max_workers=jobs()) as pool:
        failed += sum(1 for code in pool.map(formatted, batches) if code != 0)
    # gersemi spreads every file over its own workers; without its cache, which is state outside the tree.
    if cmake:
        cmake_mode = ["--check", "--diff"] if check else ["--in-place"]
        failed += subprocess.run([*deps.gersemi(), "--config", str(ROOT / ".gersemirc"), *cmake_mode, "--no-cache",
                                  "--quiet", *cmake], cwd=root, check=False).returncode != 0
    return failed


def _read(path: Path) -> str:
    """A source's text, byte for byte whatever its encoding, so that writing it back changes nothing the rules did
    not."""
    return path.read_bytes().decode("utf-8", errors="surrogateescape")


def _normalize(root: Path, sources: list[str], check: bool) -> int:
    """**The tree's spellings ahead of clang-format**, which orders the includes they add: each source rewritten, or
    with `check` each one they would change named. The count of sources that fail."""
    exists = normalize.Exists()
    failed = 0
    for name in filter(normalize.applies, sources):
        path = root / name
        text = _read(path)
        try:
            rewritten = normalize.normalized(name, text, exists=exists)
        except normalize.Unnormalizable as refusal:
            print(refusal)
            failed += 1
            continue
        if rewritten == text:
            continue
        if check:
            print(f"{name}: not in the tree's spellings; run `omw format`")
            failed += 1
        else:
            path.write_bytes(rewritten.encode("utf-8", errors="surrogateescape"))
    return failed


def changed_files(root: Path = ROOT) -> list[str]:
    """**The files the working tree changed against `HEAD`**, staged or not, and the new ones git does not ignore,
    from the root, `/`-separated; a deleted file is none."""
    named = {*output(["git", "-C", root, "diff", "--name-only", "HEAD"]).splitlines(),
             *output(["git", "-C", root, "ls-files", "--others", "--exclude-standard"]).splitlines()}
    return sorted(name for name in named if (root / name).is_file())
