import tempfile
import unittest
from contextlib import redirect_stderr, redirect_stdout
from io import StringIO
from pathlib import Path
from typing import cast
from unittest import mock

from driver import navab, revision
from driver.build import Build
from driver.exitstatus import ExitStatus
from driver.navab import STEPS, Comparison, is_whole, plan, told, wants_ab
from driver.revision import Revision
from driver.system import ROOT, Refusal
from driver.tour import Content

VANILLA = Content("vanilla", ("--content=a.esm",))


class PlanTest(unittest.TestCase):
    def test_a_line_names_the_revision_the_contents_and_the_steps(self):
        asked = plan(["--ab=master", "--each=vanilla:--content=a.esm", "--only=times,edges", "--cell=Balmora"])
        self.assertEqual((asked.revision, asked.contents, asked.rest), ("master", (VANILLA,), ("--cell=Balmora",)))
        self.assertEqual(asked.steps, ("edges", "times"), "in their own order, whatever the line's")
        spaced = plan(["--ab", "--cell=Balmora, Guild of Mages"])
        self.assertEqual((spaced.revision, spaced.rest), ("HEAD", ("--cell=Balmora, Guild of Mages",)))
        bare = plan(["--ab"])
        self.assertEqual((bare.revision, bare.contents, bare.steps), ("HEAD", (Content("player", ()),), STEPS))
        self.assertTrue(wants_ab(["--ab"]) and wants_ab(["--ab=x"]))
        self.assertFalse(wants_ab(["--against=ab"]))

    def test_what_the_steps_set_themselves_is_refused(self):
        for line in ("--only=edge", "--only=", "--walkers", "--against=x", "--content-cache=off", "--every=8",
                     "--parts=2"):
            with self.subTest(line=line), self.assertRaises(Refusal):
                plan(["--ab", line])


class ReportTest(unittest.TestCase):
    def test_the_report_is_what_is_no_line_of_the_log(self):
        self.assertEqual(told("[1/2] Building\nnav: 6 processes, their logs in x\n[17:24:37.786 I] Loading\n\n"
                              "CMake Warning at a.cmake:78 (message):\n  Copyright\n  instead\n\n"
                              "  person   2 edges\n  largest  1 edge\n"), "  person   2 edges\n  largest  1 edge")

    def test_the_walkers_report_begins_with_how_many_arrived(self):
        self.assertEqual(told("  a, door 1: arrived after 0.6 s\n[a, door 2]\n# no way after 10.0 s\n\n"
                              "1 of 2 legs arrived\nbefore: 2 of 2 legs arrived\n"),
                         "1 of 2 legs arrived\nbefore: 2 of 2 legs arrived")

    def test_an_older_run_that_found_crossed_edges_is_whole_and_one_that_broke_is_not(self):
        with tempfile.TemporaryDirectory() as name:
            folder = Path(name)
            self.assertTrue(is_whole("edges", ExitStatus.PASSED, folder))
            self.assertTrue(is_whole("walkers", ExitStatus.DIFFERED, folder))
            self.assertFalse(is_whole("edges", ExitStatus.FAILED, folder))
            (folder / "crossed.cfg").touch()
            self.assertFalse(is_whole("edges", ExitStatus.FAILED, folder))
            (folder / "crossed.cfg").write_text("[a]\n")
            self.assertTrue(is_whole("edges", ExitStatus.FAILED, folder))
            self.assertFalse(is_whole("walkers", ExitStatus.FAILED, folder))
            self.assertFalse(is_whole("edges", -9, folder))


class _Older:
    tree = Path("/older")

    def store(self) -> Path:
        return Path("/older/store")


class StepTest(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.out = Path(folder.name)
        self.lines: list[list[str]] = []
        self.ends: dict[str, int] = {}
        self.lists_meshes = True
        self.digests = {"before": "one", "after": "one"}
        patched = mock.patch.object(navab, "run_logged", self.run_logged)
        patched.start()
        self.addCleanup(patched.stop)
        build = mock.Mock(flavour="release")
        self.compared = Comparison(cast(Build, build), plan(["--ab"]), cast(Revision, _Older()), self.out)

    def run_logged(self, line, log: Path, **env) -> int:
        words = [str(part) for part in line[1:]]
        self.lines.append(words)
        side = "before" if words[0].startswith("/older") else "after"
        folder = next((Path(word[len("--out="):]) for word in words if word.startswith("--out=")), None)
        if folder is not None and words[2] == "nav" and not any(word.startswith("--tiles") for word in words):
            self.assertEqual(list(folder.iterdir()), [], "a run finds nothing of an earlier one's")
            (folder / "nav.jsonl").write_text(f'{{"build": {{"digest": "{self.digests[side]}"}}}}\n')
            if self.lists_meshes:
                (folder / "meshes.cfg").touch()
        log.write_text(f"[17:24:37.786 I] Loading\n{side} said\n")
        revision.complaints(log).write_text(f"{side} complained\n")
        return self.ends.get(side, 0)

    def ask(self, step: str) -> tuple[int, str]:
        with redirect_stdout(StringIO()) as said, redirect_stderr(StringIO()) as complained:
            status = self.compared.step(VANILLA, step)
        return status, said.getvalue() + complained.getvalue()

    def test_each_side_runs_its_own_driver_over_its_own_store(self):
        self.ends["after"] = ExitStatus.DIFFERED
        self.assertEqual(self.ask("walkers"), (ExitStatus.DIFFERED, "after said\n"))
        before, after = (self.out / f"vanilla-walkers-{side}" for side in ("before", "after"))
        self.assertEqual(self.lines, [
            ["/older/omw", "release", "nav", "--content=a.esm", "--walkers", "--content-cache=/older/store",
             f"--out={before}"],
            [str(ROOT / "omw"), "release", "nav", "--content=a.esm", "--walkers", f"--against={before}",
             f"--content-cache={self.out / 'nav-ab-store'}", f"--out={after}"]])

    def test_an_older_run_that_broke_ends_the_step(self):
        self.ends["before"] = ExitStatus.FAILED
        status, said = self.ask("edges")
        self.assertEqual((status, len(self.lines)), (ExitStatus.FAILED, 1))
        self.assertIn("before said\nbefore complained\nvanilla, edges: the run before broke", said)

    def test_a_run_of_this_tree_that_broke_is_told_with_what_it_complained_of(self):
        self.ends["after"] = ExitStatus.FAILED
        status, said = self.ask("edges")
        self.assertEqual(status, ExitStatus.FAILED)
        self.assertIn("after complained\nvanilla, edges: the run after broke", said)

    def test_a_step_run_again_finds_nothing_of_the_first(self):
        self.assertEqual(self.ask("walkers"), self.ask("walkers"))

    def test_a_revision_that_lists_no_meshes_is_told_beside_this_one_and_held_by_the_digest(self):
        self.lists_meshes = False
        status, said = self.ask("meshes")
        self.assertEqual(status, 0)
        self.assertFalse(any(word.startswith("--against") for word in self.lines[1]))
        self.assertIn("before said", said)
        self.digests["after"] = "two"
        status, said = self.ask("meshes")
        self.assertEqual(status, ExitStatus.DIFFERED)
        self.assertIn("the digests differ", said)

    def test_the_times_are_both_taken_on_the_tiles_of_this_tree(self):
        self.ends["after"] = 0
        self.assertEqual(self.ask("times"), (0, "after said\n"))
        kept = self.out / "vanilla-times-before.json"
        self.assertEqual([line[2:] for line in self.lines[1:]], [
            ["micro", "nav", f"--out={kept}"], ["micro", "nav", f"--against={kept}"]])
        self.assertEqual([line[0] for line in self.lines], [str(ROOT / "omw"), "/older/omw", str(ROOT / "omw")])


if __name__ == "__main__":
    unittest.main()
