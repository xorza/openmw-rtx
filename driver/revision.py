"""An older revision of the tree, built and run beside it: a worktree of its own under `out/`, the same one each time,
so the next revision builds only what differs. **Run through its own `omw`**, which knows its harness's switches where
this one knows only today's."""

import os
import shutil
import subprocess
import sys
from pathlib import Path

from driver.system import DEPS, OUT, ROOT, WINDOWS, Refusal, output, run

TREE = OUT / "revision"

# Held as long as the tree is used, for a second run may ask for another commit.
TREE_LOCK = OUT / "revision.lock"


class Revision:
    """The commit `named`, checked out."""

    def __init__(self, named: str, tree: Path = TREE):
        found = subprocess.run(["git", "-C", str(ROOT), "rev-parse", "--verify", "--quiet", "--end-of-options",
                                f"{named}^{{commit}}"], capture_output=True, encoding="utf-8", check=False)
        if found.returncode != 0:
            raise Refusal(f"{named} names no commit here")
        self.commit = found.stdout.strip()
        self.tree = tree
        self._check_out()
        self._refuse_other_set()

    def _check_out(self) -> None:
        if (self.tree / ".git").is_file():
            # Forced, as its own build formats what it finds changed: nobody edits here.
            run(["git", "-C", self.tree, "checkout", "--quiet", "--force", "--detach", self.commit])
        else:
            shutil.rmtree(self.tree, ignore_errors=True)
            # Forced, as git may still list a tree that was removed by hand. Never `prune`, which would drop the user's
            # own worktrees where their disk is not mounted.
            run(["git", "-C", ROOT, "worktree", "add", "--force", "--quiet", "--detach", self.tree, self.commit])
        shared = self.tree / "out" / "deps"
        if not shared.exists():
            shared.parent.mkdir(exist_ok=True)
            if WINDOWS:
                # A junction, which needs no right a link does.
                run(["cmd", "/c", "mklink", "/J", shared, DEPS], stdout=subprocess.DEVNULL)
            else:
                shared.symlink_to(DEPS, target_is_directory=True)

    def _refuse_other_set(self) -> None:
        """The set of libraries stands at one path (`deps.held_set_dir`): a build against another switches it under
        this tree, which then builds whole again."""
        ours, theirs = (output(line).strip() for line in (omw_line(ROOT, "deps-set", "--digest"),
                                                          omw_line(self.tree, "deps-set", "--digest")))
        if ours != theirs:
            raise Refusal(f"{self.commit[:12]} builds against another set of libraries ({theirs}) than this tree "
                          f"({ours}), and both would be built whole again at every switch")

    def store(self) -> Path:
        """What its runs derive from the content, kept for the next ones: the commit's alone, since only its version
        says which code made a tile."""
        stores = self.tree / "out" / "stores"
        kept = stores / self.commit
        for other in stores.glob("*"):
            if other != kept:
                shutil.rmtree(other)
        return kept


def omw_line(tree: Path, *args: str | Path) -> list[str | Path]:
    """`omw [args]` of the tree at `tree`."""
    return [sys.executable, tree / "omw", *args]


def run_logged(line: list[str | Path], log: Path, **env: str) -> int:
    """Runs `line` from `log`'s folder, what it prints into `log` and what it complains of into `complaints(log)`."""
    with log.open("w", encoding="utf-8") as said, complaints(log).open("w", encoding="utf-8") as complained:
        return subprocess.run([str(part) for part in line], cwd=log.parent, env=dict(os.environ, **env),
                              stdout=said, stderr=complained, check=False).returncode


def complaints(log: Path) -> Path:
    return log.with_suffix(".err")
