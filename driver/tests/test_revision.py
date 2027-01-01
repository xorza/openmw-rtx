import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

from driver import revision
from driver.revision import Revision, run_logged
from driver.system import Refusal


class RevisionTest(unittest.TestCase):
    """Over a repository of its own, of two commits."""

    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.root = Path(folder.name) / "root"
        self.deps = self.root / "out" / "deps"
        self.deps.mkdir(parents=True)
        self.tree = self.root / "out" / "revision"
        self.git("init", "--quiet")
        self.commits = [self.commit("one"), self.commit("two")]
        for name, value in (("ROOT", self.root), ("DEPS", self.deps)):
            patched = mock.patch.object(revision, name, value)
            patched.start()
            self.addCleanup(patched.stop)

    def git(self, *args: str) -> str:
        return subprocess.run(["git", "-c", "user.name=a", "-c", "user.email=a@b.c", "-c", "commit.gpgsign=false",
                               "-C", str(self.root), *args], check=True, capture_output=True,
                              encoding="utf-8").stdout.strip()

    def commit(self, said: str) -> str:
        """A commit whose `omw` prints `said`, as each commit's set of libraries."""
        (self.root / "omw").write_text("print('set')\n")
        (self.root / "said").write_text(said)
        self.git("add", "omw", "said")
        self.git("commit", "--quiet", "-m", said)
        return self.git("rev-parse", "HEAD")

    def test_one_tree_holds_the_revision_asked_last_and_shares_the_dependencies(self):
        first = Revision("HEAD~1", self.tree)
        self.assertEqual((first.commit, (self.tree / "said").read_text()), (self.commits[0], "one"))
        self.assertTrue((self.tree / "out" / "deps").samefile(self.deps))
        (self.tree / "said").write_text("formatted")

        second = Revision("HEAD", self.tree)
        self.assertEqual((second.commit, (self.tree / "said").read_text()), (self.commits[1], "two"))

    def test_a_revisions_store_goes_with_the_next_and_stays_for_its_own(self):
        kept = Revision("HEAD", self.tree).store()
        kept.mkdir(parents=True)
        self.assertEqual(Revision("HEAD", self.tree).store(), kept)
        self.assertTrue(kept.is_dir())
        Revision("HEAD~1", self.tree).store()
        self.assertFalse(kept.exists())

    def test_a_tree_taken_away_by_hand_is_made_again(self):
        Revision("HEAD", self.tree)
        away = self.root.parent / "away"
        self.git("worktree", "add", "--quiet", "--detach", str(away))
        shutil.move(away, away.with_name("unmounted"))
        shutil.rmtree(self.tree)
        self.assertEqual(Revision("HEAD~1", self.tree).commit, self.commits[0])
        self.assertTrue(self.deps.is_dir())
        self.assertIn(str(away), self.git("worktree", "list"), "a worktree of the user's is none of ours to drop")

    def test_no_commit_and_another_set_of_libraries_are_refused(self):
        with self.assertRaises(Refusal):
            Revision("no-such", self.tree)
        (self.root / "omw").write_text("print('another set')\n")
        with self.assertRaisesRegex(Refusal, "another set of libraries"):
            Revision("HEAD", self.tree)

    def test_a_run_goes_into_its_log_with_what_it_was_told(self):
        log = self.root / "run.log"
        script = "import os; print(os.environ['SAID']); raise SystemExit('that')"
        self.assertEqual(run_logged([sys.executable, "-c", script], log, SAID="this"), 1)
        self.assertEqual((log.read_text(), revision.complaints(log).read_text()), ("this\n", "that\n"))


if __name__ == "__main__":
    unittest.main()
