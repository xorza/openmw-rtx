import contextlib
import io
import os
import shutil
import tempfile
import unittest
from pathlib import Path
from unittest import mock

from driver import lint
from driver.lint import misnamed, spelled_long, unguarded, unhomed
from driver.system import Refusal, read_text


class LintTest(unittest.TestCase):
    def test_a_source_is_named_in_lower_case_and_digits_in_a_folder(self):
        names = ["apps/a/foo2.cpp", "apps/a/FooBar.hpp", "apps/a/foo_bar.h", "apps/a/foo.h", "top.cpp"]
        self.assertEqual([line.split(":")[0] for line in misnamed(names)],
                         ["apps/a/FooBar.hpp", "apps/a/foo_bar.h", "top.cpp"])

    def test_a_type_common_gives_the_root_is_spelled_without_its_namespace(self):
        sources = {
            "components/common/a/b.hpp": "namespace Common {\nclass B {};\nvoid c();\n}\nusing Common::B;\n",
            "apps/d.cpp": "B b;\nCommon::c();\nstd::vector<Common::B> bs;\nCommon::Bs other;\n",
        }
        self.assertEqual(spelled_long(sources), ["apps/d.cpp:3: `Common::B` is spelled `B`"])

    def test_what_stands_on_upstreams_misc_is_named_and_the_script_compilers_own_is_not(self):
        text = ("#include <components/misc/new.hpp>\n// Misc::a\nauto a = Misc::b(\"Misc::c\"); Compiler::Misc::d();\n"
                "namespace Misc\n{\nclass E;\n}\nusing ::Misc::F;\n")
        self.assertEqual(unhomed({"apps/a/b.cpp": text}),
                         [f"apps/a/b.cpp:{line}: `{what}` has no row in driver/renames.py" for line, what in (
                             (1, "components/misc/new.hpp"), (3, "Misc::b"), (4, "namespace Misc"), (8, "Misc::F"))])
        self.assertEqual(unhomed({"components/compiler/b.cpp": text}),
                         ["components/compiler/b.cpp:1: `components/misc/new.hpp` has no row in driver/renames.py"])
        self.assertEqual(unhomed({"components/misc/new.hpp": ""}),
                         ["components/misc/new.hpp: the fork has no `misc`; give it a home and a row in "
                          "driver/renames.py"])

    def test_a_header_opens_with_pragma_once_and_nothing_else_counts(self):
        headers = {
            "a.hpp": "#pragma once\n\n#include <vector>\n",
            "b.hpp": "// The licence.\n/* More of it. */\n#pragma once\n",
            "c.hpp": "#ifndef C_HPP\n#define C_HPP\n#endif\n",
            "d.hpp": "#include <vector>\n#pragma once\n",
            "e.hpp": "// Comments alone.\n",
        }
        self.assertEqual([line.split(":")[0] for line in unguarded(headers)], ["c.hpp", "d.hpp", "e.hpp"])
        self.assertIn("#ifndef C_HPP", unguarded({"c.hpp": headers["c.hpp"]})[0])

    def test_the_driver_is_linted_and_typed_for_each_system_by_the_fetched_tools_and_a_failure_names_its_tool(self):
        ran: list[list[str]] = []

        def run(command: list[str], cwd: Path, check: bool) -> mock.Mock:
            self.assertEqual(cwd, lint.ROOT)
            self.assertFalse(check)
            ran.append(command)
            # The Windows type check fails, and the others pass.
            return mock.Mock(returncode=3 if "win32" in command else 0)

        with (mock.patch.object(lint.deps, "ruff", return_value=Path("fetched/ruff")),
              mock.patch.object(lint.deps, "mypy", return_value=["python", "-c", "mypy"]),
              mock.patch.object(lint.deps, "zizmor", return_value=Path("fetched/zizmor")),
              mock.patch.object(lint, "_containers", return_value=[]),
              mock.patch.object(lint, "_agents", return_value=[]),
              mock.patch.object(lint, "_kept_deleted", return_value=[]),
              mock.patch.object(lint.subprocess, "run", side_effect=run)):
            self.assertEqual(lint._driver(), ["mypy for win32 exited with 3"])
            self.assertEqual(lint._workflows(), [])
        typed = ["--python-version", "3.11", "--platform"]
        cache = lint.OUT / "mypy"
        self.assertEqual(ran, [
            [str(Path("fetched/ruff")), "check", "--config", "driver/ruff.toml", "driver", "omw"],
            # A cache a system, so neither run checks again what the other left.
            ["python", "-c", "mypy", *typed, "linux", "--always-false", "WINDOWS", "--cache-dir", str(cache / "linux"),
             "-p", "driver"],
            ["python", "-c", "mypy", *typed, "win32", "--always-true", "WINDOWS", "--cache-dir", str(cache / "win32"),
             "-p", "driver"],
            [str(Path("fetched/zizmor")), "--offline", "."],
        ])

    def test_every_container_a_workflow_names_is_the_release_base_s_image(self):
        root = Path(tempfile.mkdtemp())
        self.addCleanup(shutil.rmtree, root)
        (root / "env").mkdir()
        (root / "env" / "release-base.Dockerfile").write_text("# base\nFROM almalinux:8@sha256:aa\nRUN true\n")
        workflows = root / ".github" / "workflows"
        workflows.mkdir(parents=True)
        (workflows / "ci.yml").write_text(
            "jobs:\n"
            "  a:\n"
            "    container: ${{ matrix.container }}\n"
            "    strategy:\n"
            "      matrix:\n"
            "        include:\n"
            "          - container: almalinux:8@sha256:aa\n"
            "          - container: almalinux:8\n")
        (workflows / "deps.yml").write_text("jobs:\n  b:\n    container: almalinux:8@sha256:bb\n")
        # A mapping's image, which nothing past the mapping is.
        (workflows / "map.yml").write_text(
            "jobs:\n"
            "  c:\n"
            "    container:\n"
            "      # Why.\n"
            "      options: --init\n"
            "      image: almalinux:9\n"
            "    services:\n"
            "      db:\n"
            "        image: postgres:18\n"
            "  d:\n"
            "    container:\n"
            "      image: 'almalinux:8@sha256:aa'\n")
        # The bare tag and another digest are found; the expression and the matching entry are not.
        wanted = "is not env/release-base.Dockerfile's almalinux:8@sha256:aa"
        self.assertEqual(lint._containers(root), [
            f".github/workflows/ci.yml:8: container almalinux:8 {wanted}",
            f".github/workflows/deps.yml:3: container almalinux:8@sha256:bb {wanted}",
            f".github/workflows/map.yml:6: container almalinux:9 {wanted}",
        ])

        # The tree's own workflows hold.
        self.assertEqual(lint._containers(lint.ROOT), [])

    def test_no_job_runs_the_tree_its_agent_edited_and_the_one_that_does_names_no_secret(self):
        root = Path(tempfile.mkdtemp())
        self.addCleanup(shutil.rmtree, root)
        for action, runs in (("agent", "true"), ("tidy-up", "git add --all"), ("formats", "python3 omw format"),
                             ("laid-out", "python3 omw format")):
            (root / ".github" / "actions" / action).mkdir(parents=True)
            (root / ".github" / "actions" / action / "action.yml").write_text(
                f"# omw, said\nruns:\n  steps:\n    - run: {runs}\n")
        workflows = root / ".github" / "workflows"
        workflows.mkdir()
        agent = ("            - uses: $/.github/actions/agent\n"
                 "              with:\n"
                 "                  token: ${{ secrets.AGENT }}\n"
                 "                  prompt: |\n"
                 "                      Then `omw format` runs, and a git merge.\n")
        (workflows / "upstream.yml").write_text(
            "on: push\n"
            "jobs:\n"
            "    sound:\n"
            "        steps:\n"
            "            - run: python3 omw upstream-merge\n"
            f"{agent}"
            "            # Not omw.\n"
            "            - run: git merge-base a b\n"
            "            - uses: $/.github/actions/tidy-up\n"
            "    lays-out:\n"
            "        steps:\n"
            "            - uses: $/.github/actions/laid-out\n"
            "    formats:\n"
            "        steps:\n"
            f"{agent}"
            "            - uses: $/.github/actions/formats\n"
            "    named:\n"
            "        steps:\n"
            "            - name: The agent\n"
            "              uses: $/.github/actions/agent\n"
            "            - run: python3 omw format\n"
            "    trusts:\n"
            "        steps:\n"
            "            - uses: $/.github/actions/laid-out\n"
            "              env:\n"
            "                  TOKEN: ${{ secrets.AGENT }}\n")
        where = ".github/workflows/upstream.yml"
        self.assertEqual(lint._agents(root), [
            f"{where}:24: formats runs the tree its agent edited",
            f"{where}:29: named runs the tree its agent edited",
            f"{where}:34: trusts lays out a tree an agent edited, and names a secret",
        ])

        # The tree's own workflows hold, and their agents' jobs are among what was read.
        self.assertEqual(lint._agents(lint.ROOT), [])
        jobs = lint._jobs(read_text(lint.ROOT / ".github" / "workflows" / "upstream.yml"))
        self.assertEqual([name for name, lines in jobs.items()
                          if any(line.strip().endswith("$/.github/actions/agent") for _, line in lines)],
                         ["merge", "review", "fix"])

    def test_a_path_kept_deleted_is_out_of_the_tree_and_what_the_note_calls_kept_deleted_is_listed(self):
        root = Path(tempfile.mkdtemp())
        self.addCleanup(shutil.rmtree, root)
        (root / ".github").mkdir()
        (root / ".notes").mkdir()
        (root / "docs").mkdir()
        (root / "docs" / "kept.md").write_text("still here\n")
        (root / "files" / "mac").mkdir(parents=True)
        (root / ".github" / "kept-deleted.txt").write_text(
            "files/logo/\n"
            "docs/kept.md\n"
            "\n"
            " CI/padded.sh\n"
            "files/logo/\n"
            "files/mac/\n"
            "files/openmw.appdata.xml\n")
        # Wrapped as the note is: a parenthesis that ends `, kept deleted)` names its paths, and one under a listed
        # folder is listed. A path the note names anywhere else is nothing to the list.
        (root / ".notes" / "UPSTREAM.md").write_text(
            "- The logo goes (`files/logo/star.png`, `files/shaders/logo.vert` and\n"
            "  `files/shaders/logo.frag`, kept deleted), and `apps/kept.cpp` stays.\n"
            "- The metadata (`files/openmw.appdata.xml`, kept deleted).\n")
        self.assertEqual(lint._kept_deleted(root), [
            ".github/kept-deleted.txt:2: docs/kept.md is in the tree, and the next merge of upstream would delete it",
            ".github/kept-deleted.txt:3: a line is one path and nothing else",
            ".github/kept-deleted.txt:4: a line is one path and nothing else",
            ".github/kept-deleted.txt:5: files/logo/ is listed twice",
            ".github/kept-deleted.txt:6: files/mac/ is in the tree, and the next merge of upstream would delete it",
            ".notes/UPSTREAM.md: files/shaders/logo.vert is called kept deleted, "
            "and .github/kept-deleted.txt does not list it",
            ".notes/UPSTREAM.md: files/shaders/logo.frag is called kept deleted, "
            "and .github/kept-deleted.txt does not list it",
        ])

        # The tree's own list holds, and names what the note calls kept deleted: the logo and the metadata.
        self.assertEqual(lint._kept_deleted(lint.ROOT), [])
        kept = (lint.ROOT / ".github" / "kept-deleted.txt").read_text().splitlines()
        for path in ["files/logo/", "files/shaders/compatibility/logo.vert", "files/openmw.appdata.xml"]:
            self.assertIn(path, kept)

    def test_a_push_of_each_input_of_the_set_starts_the_workflow_that_builds_it(self):
        root = Path(tempfile.mkdtemp())
        self.addCleanup(shutil.rmtree, root)
        workflow = root / ".github" / "workflows" / "deps.yml"
        workflow.parent.mkdir(parents=True)
        # An input among another key's list is no path the push is held to.
        workflow.write_text("on:\n  push:\n    paths:\n      - vcpkg.json\n      - \"vcpkg/**\"\n    tags:\n"
                            "      - env/base\n")
        with mock.patch.object(lint.deps, "SET_INPUTS", ("vcpkg.json", "vcpkg/*", "env/base", "ports/*")):
            self.assertEqual(lint._set_paths(root), [
                ".github/workflows/deps.yml: a push of env/base, an input of the set, does not start it",
                ".github/workflows/deps.yml: a push of ports/**, an input of the set, does not start it"])
        self.assertEqual(lint._set_paths(lint.ROOT), [])

    def test_lupdate_is_the_vcpkg_sets_and_nothing_on_the_path_or_in_the_environment(self):
        with mock.patch.object(lint.deps, "set_tool", return_value=Path("set/lupdate")) as tool, \
                mock.patch.dict(os.environ, {"LUPDATE": "elsewhere/lupdate"}), \
                mock.patch("driver.system.on_path", return_value="path/lupdate"):
            self.assertEqual(lint._lupdate(), str(Path("set/lupdate")))
        tool.assert_called_once_with("Qt6/bin", "lupdate")

    def test_translations_regenerates_every_ts_file_and_purges_only_when_asked(self):
        with mock.patch.object(lint, "_lupdate", return_value="lupdate"), \
                mock.patch.object(lint.subprocess, "run") as ran:
            self.assertEqual(lint.translations([]), 0)
            kept = [call.args[0] for call in ran.call_args_list]
            ran.reset_mock()
            self.assertEqual(lint.translations(["--purge"]), 0)
            purged = [call.args[0] for call in ran.call_args_list]
        # One lupdate a group, over the group's sources into every one of its .ts files.
        self.assertEqual(len(kept), len(lint.TRANSLATIONS))
        for command, (sources, pattern) in zip(kept, lint.TRANSLATIONS, strict=True):
            ts = sorted(str(path) for path in (lint.ROOT / "files" / "lang").glob(pattern))
            self.assertTrue(ts, pattern)
            self.assertEqual(command, ["lupdate", "-silent", "-locations", "none", *sources, "-ts", *ts])
        # --purge adds -no-obsolete and changes nothing else.
        self.assertEqual(purged, [[*command[:4], "-no-obsolete", *command[4:]] for command in kept])
        with self.assertRaisesRegex(Refusal, "--purge"):
            lint.translations(["--prune"])

    def test_a_check_nobody_has_is_refused_before_any_runs_and_a_refusal_leaves_the_findings_before_it(self):
        with self.assertRaisesRegex(Refusal, "no check is called style"):
            lint.lint(["names", "style"])

        def refused() -> list[str]:
            raise Refusal("zizmor 1.30.1, the version CI pins, is not on the PATH")

        checks = {"first": lambda: ["a.cmake:2: indented with a tab"], "second": refused}
        printed = io.StringIO()
        with mock.patch.dict(lint.CHECKS, checks, clear=True), contextlib.redirect_stdout(printed), \
                self.assertRaises(Refusal):
            lint.lint([])
        self.assertEqual(printed.getvalue(), "a.cmake:2: indented with a tab\n")


if __name__ == "__main__":
    unittest.main()
