import contextlib
import io
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

from driver import formatting
from driver.system import ROOT


class FormatTreeTest(unittest.TestCase):
    def test_named_files_narrow_the_tree_to_its_own_sources_and_check_changes_nothing(self):
        ran = []
        codes = {"cf": 0, "g": 0}
        # The tree's own configuration by its path, which neither finds from a folder outside the tree.
        style, config = f"--style=file:{ROOT / '.clang-format'}", ["--config", str(ROOT / ".gersemirc")]

        def run(command, **_options):
            ran.append(command)
            return subprocess.CompletedProcess(command, codes[command[0]])

        def files(*pathspecs):
            if pathspecs == formatting.CMAKE_SOURCES:
                return ["CMakeLists.txt", "cmake/x.cmake"]
            return ["a.cpp", "b.hpp", "c.h"]

        with (mock.patch.object(formatting, "working_tree_files", side_effect=files),
              mock.patch.object(formatting.deps, "clang_format", return_value=Path("cf")),
              mock.patch.object(formatting.deps, "gersemi", return_value=["g"]),
              mock.patch.object(formatting.subprocess, "run", side_effect=run)):
            named = ["a.cpp", "c.h", "extern/x.cpp", "README.md", "CMakeLists.txt"]
            self.assertEqual(formatting.format_files(named), 0)
            self.assertEqual(ran, [["cf", style, "-i", "a.cpp", "c.h"],
                                   ["g", *config, "--in-place", "--no-cache", "--quiet", "CMakeLists.txt"]])
            ran.clear()
            # No CMake file named, no gersemi.
            self.assertEqual(formatting.format_files(["b.hpp"]), 0)
            self.assertEqual(ran, [["cf", style, "-i", "b.hpp"]])
            ran.clear()
            self.assertEqual(formatting.format_tree(["--check"]), 0)
            self.assertEqual(ran, [["cf", style, "--dry-run", "-Werror", "a.cpp", "b.hpp", "c.h"],
                                   ["g", *config, "--check", "--diff", "--no-cache", "--quiet", "CMakeLists.txt",
                                    "cmake/x.cmake"]])
            # A CMake file out of its layout fails the check as a C++ source does.
            codes["g"] = 1
            self.assertEqual(formatting.format_tree(["--check"]), 1)
            ran.clear()
            # What names nothing is refused, and none of the tree is taken for it.
            for wrong in (["--fix"], ["--check", "apps/nonesuch.cpp"]):
                with self.assertRaises(formatting.Refusal):
                    formatting.format_tree(wrong)
            self.assertEqual(formatting.format_files([]), 0)
            self.assertEqual(ran, [])

    def test_a_tree_elsewhere_is_laid_out_in_place_and_a_file_refused_stays_as_it_was(self):
        root = Path(self.enterContext(tempfile.TemporaryDirectory()))
        folders = []

        def run(command, cwd, **_options):
            folders.append((command[0], cwd))
            return subprocess.CompletedProcess(command, 0)

        texts = {"apps/x/a.hpp": "#ifndef A\n#define A\n\nunsigned a;\n#endif\n",
                 # Qt compares the type by its spelling here, so it is no integer to respell.
                 "apps/x/b.cpp": "auto a = Q_ARG(int, 1);\n"}
        (root / "apps" / "x").mkdir(parents=True)
        for name, text in texts.items():
            (root / name).write_text(text)
        with (mock.patch.object(formatting.deps, "clang_format", return_value=Path("cf")),
              mock.patch.object(formatting.deps, "gersemi", return_value=["g"]),
              mock.patch.object(formatting.subprocess, "run", side_effect=run),
              contextlib.redirect_stdout(io.StringIO())):
            self.assertEqual(formatting.lay_out(root, list(texts), ["CMakeLists.txt"]), 1)
        self.assertEqual((root / "apps/x/a.hpp").read_text(),
                         "#pragma once\n\n#include <cstdint>\n\nstd::uint32_t a;\n")
        self.assertEqual((root / "apps/x/b.cpp").read_text(), texts["apps/x/b.cpp"])
        self.assertEqual(folders, [("cf", root), ("g", root)])

    @unittest.skipIf(sys.platform == "win32", "making a link asks for a right a Windows account lacks")
    def test_a_link_is_left_alone_and_so_is_what_it_points_to(self):
        root, outside = (Path(self.enterContext(tempfile.TemporaryDirectory())) for _ in range(2))
        (outside / "x.cpp").write_text("unsigned a;\n")
        (root / "apps").mkdir()
        (root / "apps" / "link.cpp").symlink_to(outside / "x.cpp")
        (root / "link.cmake").symlink_to(outside / "x.cpp")
        with (mock.patch.object(formatting.deps, "clang_format", return_value=Path("cf")),
              mock.patch.object(formatting.subprocess, "run") as run):
            self.assertEqual(formatting.lay_out(root, ["apps/link.cpp"], ["link.cmake"]), 0)
        run.assert_not_called()
        self.assertEqual((outside / "x.cpp").read_text(), "unsigned a;\n")


class SourcesTest(unittest.TestCase):
    def test_the_tree_formats_its_own_cmake_and_no_copy_of_another_projects(self):
        root = Path(tempfile.mkdtemp())
        self.addCleanup(shutil.rmtree, root)
        names = ["CMakeLists.txt", "cmake/Flags.cmake", "apps/x/CMakeLists.txt", "extern/CMakeLists.txt",
                 "extern/oics/CMakeLists.txt", "vcpkg/triplets/x64-linux-openmw.cmake",
                 "vcpkg/ports/uriparser/portfile.cmake", "README.md"]
        for name in names:
            (root / name).parent.mkdir(parents=True, exist_ok=True)
            (root / name).write_text("x\n")
        subprocess.run(["git", "init", "-q", str(root)], check=True)
        self.assertEqual(sorted(formatting.working_tree_files(*formatting.CMAKE_SOURCES, root=root)),
                         ["CMakeLists.txt", "apps/x/CMakeLists.txt", "cmake/Flags.cmake", "extern/CMakeLists.txt",
                          "vcpkg/triplets/x64-linux-openmw.cmake"])


class ChangedFilesTest(unittest.TestCase):
    def test_what_changed_against_head_and_what_is_new_and_nothing_deleted(self):
        # A `TemporaryDirectory`, whose cleanup makes a read-only file writable before removing it, as Windows
        # removes none of git's objects otherwise.
        root = Path(self.enterContext(tempfile.TemporaryDirectory()))
        git = ["git", "-C", str(root), "-c", "user.name=t", "-c", "user.email=t@t"]
        subprocess.run(["git", "init", "-q", str(root)], check=True)
        for name in ("same.cpp", "edited.cpp", "staged.cpp", "gone.cpp"):
            (root / name).write_text("int a;\n")
        (root / ".gitignore").write_text("ignored.cpp\n")
        subprocess.run([*git, "add", "."], check=True)
        subprocess.run([*git, "commit", "-q", "-m", "x"], check=True)
        self.assertEqual(formatting.changed_files(root), [], "a clean tree names a file")

        (root / "edited.cpp").write_text("int b;\n")
        (root / "staged.cpp").write_text("int c;\n")
        subprocess.run([*git, "add", "staged.cpp"], check=True)
        (root / "gone.cpp").unlink()
        (root / "new.cpp").write_text("int d;\n")
        (root / "ignored.cpp").write_text("int e;\n")
        self.assertEqual(formatting.changed_files(root), ["edited.cpp", "new.cpp", "staged.cpp"])


if __name__ == "__main__":
    unittest.main()
