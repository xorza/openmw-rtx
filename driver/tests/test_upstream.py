import contextlib
import io
import os
import re
import subprocess
import tempfile
import unittest
from pathlib import Path
from unittest import mock

from driver import upstream
from driver.system import UPSTREAM, Refusal, read_text


def lay_out(root: Path, sources: list[str], cmake: list[str]) -> int:
    """A stand-in for the tree's formatter with one rule: no space inside parentheses."""
    print("a file refused")
    for name in [*sources, *cmake]:
        # Made anew, as clang-format makes it: no program, whatever it was. Its line ends stay.
        text = (root / name).read_bytes()
        (root / name).unlink()
        (root / name).write_bytes(re.sub(rb"\(\s*(.*?)\s*\)", rb"(\1)", text))
    return 0


def source(*values: int, spaced: bool = False) -> str:
    """A line a value, as upstream spaces it or as the fork does."""
    return "".join(f"int v{at}(  {value} );\n" if spaced else f"int v{at}({value});\n"
                   for at, value in enumerate(values))


class UpstreamTest(unittest.TestCase):
    """A fork that laid upstream's tree out, moved `old/a.cpp` to `new/b.cpp` with its first line changed, and keeps
    `gone/` deleted."""

    def setUp(self):
        self.root = Path(self.enterContext(tempfile.TemporaryDirectory())).resolve()
        # Away from the user's and the system's configuration, whose signing or hooks would fail a commit.
        self.enterContext(mock.patch.dict(os.environ, {
            "GIT_CONFIG_GLOBAL": os.devnull, "GIT_CONFIG_NOSYSTEM": "1", "GIT_AUTHOR_NAME": "t",
            "GIT_AUTHOR_EMAIL": "t@t", "GIT_COMMITTER_NAME": "t", "GIT_COMMITTER_EMAIL": "t@t"}))
        self.enterContext(mock.patch.object(upstream, "fetch_upstream"))
        self.enterContext(mock.patch.object(upstream.formatting, "lay_out", side_effect=lay_out))
        self.said_aside = self.enterContext(contextlib.redirect_stderr(io.StringIO()))

        self.git("init", "-q", "-b", "theirs")
        self.commit({"old/a.cpp": source(*range(8), spaced=True), "same.cpp": source(1, 2, spaced=True),
                     "both.cpp": source(1, 2, 3, spaced=True), "gone/x.cpp": source(1, spaced=True),
                     "notes.txt": "f(  1 )\n"})
        self.base = self.git("rev-parse", "HEAD")
        self.git("update-ref", UPSTREAM, "HEAD")
        self.git("checkout", "-q", "-b", "ours")
        self.commit({"old/a.cpp": None, "new/b.cpp": source(70, *range(1, 8)), "same.cpp": source(1, 2),
                     "both.cpp": source(1, 20, 3), "gone/x.cpp": None, ".github/kept-deleted.txt": "gone/\n",
                     ".gitattributes": "*.cpp text eol=lf\n"})

    def git(self, *args: str) -> str:
        return subprocess.run(["git", "-C", self.root, *args], check=True, capture_output=True,
                              text=True).stdout.strip()

    def commit(self, files: dict[str, str | None]) -> None:
        for name, text in files.items():
            path = self.root / name
            if text is None:
                path.unlink()
                if not any(path.parent.iterdir()):
                    path.parent.rmdir()
            else:
                path.parent.mkdir(parents=True, exist_ok=True)
                path.write_text(text)
        self.git("add", "--all")
        self.git("commit", "-q", "-m", "change")

    def theirs(self, files: dict[str, str | None]) -> None:
        """Upstream's master moved on by a commit of `files`."""
        self.git("checkout", "-q", "theirs")
        self.commit(files)
        self.git("update-ref", UPSTREAM, "HEAD")
        self.git("checkout", "-q", "ours")

    def merge(self, *args: str) -> str:
        said = io.StringIO()
        with contextlib.redirect_stdout(said):
            self.assertEqual(upstream.merge([*args], self.root), 0)
        return said.getvalue()

    def diff(self, *args: str) -> str:
        with tempfile.TemporaryDirectory() as folder:
            out = Path(folder) / "out"
            self.assertEqual(upstream.diff([f"--output={out}", *args], self.root), 0)
            return out.read_text()

    def test_the_diff_is_of_what_the_fork_changed_and_a_moved_file_stands_beside_what_it_was(self):
        # Neither the file laid out alone nor the folder kept deleted; of the moved
        # one, seven lines of eleven bytes in the 89 it has now.
        self.assertEqual(self.diff("--name-status"),
                         "A\t.gitattributes\nA\t.github/kept-deleted.txt\nM\tboth.cpp\nR086\told/a.cpp\tnew/b.cpp\n")
        # What is no source keeps its spaces.
        self.assertEqual(self.git("show", f"{upstream.LAID_OUT}:notes.txt"), "f(  1 )")
        self.assertEqual(self.git("rev-parse", f"{upstream.LAID_OUT}^"), self.base)

        # What the formatter says is no part of the diff.
        said = io.StringIO()
        with contextlib.redirect_stdout(said):
            self.diff()
        self.assertEqual(said.getvalue(), "")
        self.assertIn("a file refused", self.said_aside.getvalue())

        # The same commit again, so a tool that keeps what it read of it keeps it.
        made = self.git("rev-parse", upstream.LAID_OUT)
        self.diff()
        self.assertEqual(self.git("rev-parse", upstream.LAID_OUT), made)

    def test_a_path_named_narrows_the_diff_and_a_moved_file_is_found_by_either_name(self):
        for name in ("new/b.cpp", "new", "old/a.cpp"):
            with self.subTest(name=name):
                self.assertEqual(self.diff("--name-status", str(self.root / name)), "R086\told/a.cpp\tnew/b.cpp\n")
        self.assertEqual(self.diff("--name-status", "--", str(self.root / "both.cpp")), "M\tboth.cpp\n")
        self.assertEqual(self.diff("--name-status", str(self.root / "same.cpp")), "")
        # Of no tree, out of the tree, and upstream's alone, which the fork keeps deleted.
        for wrong in (self.root / "nonesuch.cpp", self.root.parent, self.root / "gone"):
            with self.subTest(wrong=wrong), self.assertRaises(Refusal):
                upstream.diff([str(wrong)], self.root)

    def test_upstreams_edit_lands_in_the_moved_file_in_the_forks_layout(self):
        self.theirs({"old/a.cpp": source(*range(7), 700, spaced=True), "old/c.cpp": source(5, spaced=True),
                     "gone/x.cpp": source(2, spaced=True), "gone/y.cpp": source(3, spaced=True)})
        self.assertEqual(self.merge(), "files left to resolve: 0\n")

        self.assertEqual((self.root / "new/b.cpp").read_text(), source(70, *range(1, 7), 700))
        # A file upstream adds stays where it put it, though the fork moved all else out of the folder; and what is
        # kept deleted stays so, an addition under it too.
        self.assertEqual(self.git("status", "--porcelain"), "M  new/b.cpp\nA  old/c.cpp")

        # Committed, the merge is one of upstream's own history, so the next starts from there.
        self.git("commit", "-q", "--no-edit")
        self.assertEqual(self.git("rev-parse", "HEAD^2"), self.git("rev-parse", UPSTREAM))
        self.assertEqual(self.git("log", "-1", "--format=%s"), "Merge upstream/master into ours")
        self.assertEqual(self.merge(), "the branch holds all of upstream's master\n")

    def test_a_file_the_table_renames_is_merged_by_the_forks_name_however_little_is_alike(self):
        rows = {"named/a.cpp": "ours/z.cpp"}
        self.enterContext(mock.patch.object(upstream.renames, "path", side_effect=lambda name: rows.get(name, name)))
        self.theirs({"named/a.cpp": source(1, 2, 3, 4, spaced=True)})
        self.assertEqual(self.merge(), "files left to resolve: 0\n")
        self.git("commit", "-q", "-m", "merge")
        self.commit({"ours/z.cpp": source(1) + "// Nothing else is as it was.\n" * 20 + source(4)})

        self.theirs({"named/a.cpp": source(10, 2, 3, 4, spaced=True)})
        self.assertIn("ours/z.cpp", self.merge())
        self.assertEqual(self.diff("--name-status", str(self.root / "named/a.cpp")).split("\t")[-1], "ours/z.cpp\n")

    def test_a_file_upstream_moved_takes_the_forks_edit_with_it(self):
        self.theirs({"both.cpp": None, "moved/both.cpp": source(1, 2, 3, spaced=True)})
        self.merge()
        self.assertEqual(self.git("status", "--porcelain"), "R  both.cpp -> moved/both.cpp")
        self.assertEqual((self.root / "moved/both.cpp").read_text(), source(1, 20, 3))

    def test_a_limit_on_a_diffs_renames_in_the_users_settings_hides_no_moved_file(self):
        more = {f"old/{at}.cpp": source(*range(at * 20, at * 20 + 8), spaced=True) for at in range(1, 4)}
        self.theirs(more)
        self.merge()
        self.git("commit", "-q", "--no-edit")
        self.commit(dict.fromkeys(more)
                    | {f"new/moved{at}.cpp": source(1000, *range(at * 20 + 1, at * 20 + 8)) for at in range(1, 4)})
        self.theirs({name: text.replace("v7(  ", "v7(  9") for name, text in more.items()})
        self.git("config", "diff.renameLimit", "1")
        self.assertEqual(self.merge(), "files left to resolve: 0\n")
        for at in range(1, 4):
            self.assertEqual((self.root / f"new/moved{at}.cpp").read_text(),
                             source(1000, *range(at * 20 + 1, at * 20 + 7), int(f"9{at * 20 + 7}")))

    def test_upstreams_line_ends_and_modes_are_no_edit(self):
        self.git("checkout", "-q", "theirs")
        self.git("config", "core.autocrlf", "false")
        (self.root / "ends.cpp").write_bytes(b"int a(  1 );\r\nint b(  2 );\r\nint c(  3 );\r\n")
        self.git("add", "ends.cpp")
        self.git("update-index", "--chmod=+x", "ends.cpp")
        self.git("commit", "-q", "-m", "ends")
        self.git("update-ref", UPSTREAM, "HEAD")
        self.git("checkout", "-q", "-f", "ours")
        self.merge()
        self.git("commit", "-q", "--no-edit")
        made = self.git("ls-files", "-s", "ends.cpp").split()
        self.assertEqual(made[0], "100755")
        self.assertEqual(self.git("cat-file", "-s", made[1]), str(len("int a(1);\n" * 3)))
        self.assertEqual(self.diff("--name-status", str(self.root / "ends.cpp")), "")

    def test_a_file_of_the_users_in_the_way_stops_the_merge_with_nothing_changed(self):
        self.theirs({"notes2.txt": "theirs\n", "both.cpp": source(1, 200, 3, spaced=True)})
        (self.root / "notes2.txt").write_text("mine\n")
        with self.assertRaises(subprocess.CalledProcessError):
            upstream.merge([], self.root)
        self.assertEqual((self.root / "notes2.txt").read_text(), "mine\n")
        self.assertEqual(self.git("status", "--porcelain"), "?? notes2.txt")
        self.assertFalse((self.root / ".git" / "MERGE_HEAD").exists())

    def test_a_line_both_changed_is_a_conflict_with_each_side_written_out(self):
        self.theirs({"both.cpp": source(1, 200, 3, spaced=True), "old/a.cpp": source(7, *range(1, 8), spaced=True)})
        sides = Path(self.enterContext(tempfile.TemporaryDirectory()))
        self.assertEqual(self.merge(f"--sides={sides}"), "files left to resolve: 2\nboth.cpp\nnew/b.cpp\n")

        self.assertEqual((self.root / "both.cpp").read_text(),
                         "int v0(1);\n<<<<<<< HEAD\nint v1(20);\n=======\nint v1(200);\n"
                         f">>>>>>> {upstream.MERGED}\nint v2(3);\n")
        self.assertEqual(self.git("diff", "--name-only", "--diff-filter=U"), "both.cpp\nnew/b.cpp")
        # The moved file's sides stand under the name the merge has for it, whatever each side calls it.
        for suffix, first in ((".base", 0), (".fork", 70), (".upstream", 7)):
            self.assertEqual((sides / f"new/b.cpp{suffix}").read_text(), source(first, *range(1, 8)))
        changed = (sides / "new/b.cpp.upstream.diff").read_text()
        self.assertEqual([line for line in changed.splitlines() if re.match(r"[-+]\w", line)],
                         ["-int v0(0);", "+int v0(7);"])
        self.assertFalse((sides / "new/b.cpp.merged.diff").exists())

        # The merge made, its sides again out of the commit, with what it changed in the fork's file.
        (self.root / "both.cpp").write_text(source(1, 220, 3))
        (self.root / "new/b.cpp").write_text(source(77, *range(1, 8)))
        self.git("commit", "-q", "--all", "--no-edit")
        with tempfile.TemporaryDirectory() as folder:
            files, again = Path(folder) / "edited.txt", Path(folder) / "sides"
            files.write_text("new/b.cpp\n\nsame.cpp\n")
            self.assertEqual(upstream.sides(["--merge=HEAD", f"--files={files}", str(again)], self.root), 0)
            for suffix in (".base", ".fork", ".upstream", ".upstream.diff"):
                self.assertEqual(read_text(again / f"new/b.cpp{suffix}"), read_text(sides / f"new/b.cpp{suffix}"))
            merged = (again / "new/b.cpp.merged.diff").read_text()
            self.assertEqual([line for line in merged.splitlines() if re.match(r"[-+]\w", line)],
                             ["-int v0(70);", "+int v0(77);"])
            self.assertFalse((again / "both.cpp.base").exists(), "a file the list does not name")

    def test_an_edit_to_a_file_the_fork_deleted_and_the_list_leaves_out_is_a_conflict(self):
        self.commit({"both.cpp": None})
        self.theirs({"both.cpp": source(1, 200, 3, spaced=True)})
        self.assertEqual(self.merge(), "files left to resolve: 1\nboth.cpp\n")
        self.assertEqual(self.git("status", "--porcelain"), "DU both.cpp")

    def test_a_merge_starts_from_a_clean_tree(self):
        self.theirs({"both.cpp": source(1, 200, 3, spaced=True)})
        (self.root / "same.cpp").write_text("changed\n")
        with self.assertRaisesRegex(Refusal, "clean tree"):
            upstream.merge([], self.root)
        self.git("checkout", "same.cpp")
        self.merge()
        with self.assertRaisesRegex(Refusal, "clean tree"):
            upstream.merge([], self.root)
