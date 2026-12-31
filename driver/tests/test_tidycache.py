import hashlib
import json
import os
import shutil
import tempfile
import unittest
from unittest import mock
from pathlib import Path

from driver import tidycache
from driver.tidycache import ABSENT, Compile, Digests, Read, Remembered

# Written well before any run under test starts: 2001-09-09.
BEFORE_NS = 1_000_000_000 * 1_000_000_000


class FolderTest(unittest.TestCase):
    def setUp(self) -> None:
        self.folder = Path(tempfile.mkdtemp())
        self.addCleanup(shutil.rmtree, self.folder)

    def write(self, name: str, text: str, modified_ns: int = BEFORE_NS) -> str:
        path = self.folder / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(text, encoding="utf-8")
        os.utime(path, ns=(modified_ns, modified_ns))
        return str(path)


class DependenciesTest(unittest.TestCase):
    def test_every_prerequisite_made_plain_and_absolute_and_the_target_left_out(self):
        directory = Path("/build/debug").resolve()
        text = ("a.o: /src/a.cpp /src/a.hpp \\\n"
                "  ../../src/x/../b.hpp /src/with\\ space.hpp /src/hash\\#.hpp /src/dollar$$.hpp \\\n"
                "  /usr/include/c++/v1/vector\n")
        # Absolute as the system reads a rooted path: on Windows, on the drive of the folder it is named from, which
        # here is the working folder's.
        self.assertEqual(tidycache.dependencies(text, directory),
                         [os.path.abspath(path) for path in (
                             "/src/a.cpp", "/src/a.hpp", directory / "../../src/b.hpp", "/src/with space.hpp",
                             "/src/hash#.hpp", "/src/dollar$.hpp", "/usr/include/c++/v1/vector")])
        # A target a drive's colon stands in, and Windows' line ends.
        self.assertEqual(tidycache.dependencies("C:\\b\\a.obj: a.cpp \\\r\n  h.h\r\n", directory),
                         [os.path.normpath(directory / "a.cpp"), os.path.normpath(directory / "h.h")])
        self.assertEqual(tidycache.dependencies("a.o:\n", directory), [])
        self.assertEqual(tidycache.dependencies("", directory), [], "no rule names nothing")


class ConfigurationsTest(FolderTest):
    def test_every_folder_above_every_read_up_to_the_root_once(self):
        a = str(self.folder / "x" / "y" / "a.hpp")
        b = str(self.folder / "x" / "b.hpp")
        found = tidycache.configurations([a, b])
        above = [self.folder / "x" / "y", self.folder / "x", *self.folder.parents, self.folder]
        self.assertEqual(found, {str(folder / ".clang-tidy") for folder in above})
        self.assertEqual(tidycache.configurations([]), set())


class KeyTest(FolderTest):
    def test_a_file_s_digest_is_its_contents_and_a_compile_s_its_folder_and_command(self):
        a = self.write("a.hpp", "a")
        missing = str(self.folder / ".clang-tidy")
        digests = Digests()
        digests.fill([a, missing])
        self.assertEqual(digests[missing], ABSENT)
        # SHA-256 of the one byte "a".
        self.assertEqual(digests[a], "ca978112ca1bbdcafac231b39a23dc4da786eff8147c4e72b9807785afee48bb")

        compile = Compile("/build", "c++ -c a.cpp")
        # SHA-256 of "<the digest of the port the clang-tidy is built from>\n/build\nc++ -c a.cpp\n" and what the
        # run adds to a compile under GCC's driver, "--extra-arg=-U_FORTIFY_SOURCE\n".
        with mock.patch.object(tidycache.deps, "clang_tidy_digest", return_value="pin"):
            self.assertEqual(tidycache.command_digest(compile),
                             "5effa78d9fd1bec160961ee0b7bbd3a07ae36bd5a38849a9ffecf8b969923605")
            pinned = tidycache.command_digest(compile)
        self.assertNotEqual(tidycache.command_digest(compile), pinned, "another clang-tidy")
        self.assertNotEqual(tidycache.command_digest(Compile("/other", compile.command)),
                            tidycache.command_digest(compile))
        self.assertNotEqual(tidycache.command_digest(Compile(compile.directory, "c++ -O2 -c a.cpp")),
                            tidycache.command_digest(compile))
        # What the run adds to an MSVC compile is how it ran too, each flag on a line of its own after the command.
        msvc = Compile("/build", "cl.exe /arch:SSE4.2 /c a.cpp")
        with mock.patch.object(tidycache.deps, "clang_tidy_digest", return_value="pin"):
            self.assertEqual(tidycache.command_digest(msvc), hashlib.sha256(
                b"pin\n/build\ncl.exe /arch:SSE4.2 /c a.cpp\n--extra-arg=/clang:-march=x86-64-v2\n"
                b"--checks=-bugprone-exception-escape,-readability-inconsistent-declaration-parameter-name\n").hexdigest())

    def test_a_read_the_dependency_file_may_miss_by_either_driver_s_spelling(self):
        for command in ("clang++ -Xclang -include-pch -Xclang cmake_pch.hxx.pch -c a.cpp",
                        "cl.exe /Yucmake_pch.hxx /c a.cpp", "clang-cl -Yupch.h a.cpp", "clang++ @flags.rsp",
                        "clang++ -ivfsoverlay o.yaml -c a.cpp", "clang++ --config=c.cfg a.cpp",
                        "clang++ -fmodule-map-file=m.modulemap a.cpp", "clang++ -fsanitize-ignorelist=i.txt a.cpp"):
            with self.subTest(command=command):
                self.assertTrue(Compile("/b", command).reads_unlisted)
        # A forced include is named; a flag's letters inside a path or another flag are no flag.
        self.assertFalse(Compile("/b", "clang++ -include config.h -I/a/Yuki -isystem /usr/include -DX=@ -c a.cpp")
                         .reads_unlisted)
        self.assertFalse(Compile("/b", "cl.exe /FIforced.h /c a.cpp").reads_unlisted)

    def test_the_dependency_file_by_the_driver_s_mode_which_the_program_s_name_says(self):
        into = Path("/scratch/0.d")
        gcc = [f"--extra-arg=-Wp,-MD,{into}", "--extra-arg=-U_FORTIFY_SOURCE"]
        msvc = [f"--extra-arg=/clang:-Wp,-MD,{into}",
                "--checks=-bugprone-exception-escape,-readability-inconsistent-declaration-parameter-name"]
        for command, wanted in (("/usr/bin/clang++ -c a.cpp", gcc), ("c++ -c a.cpp", gcc), ("g++ -c a.cpp", gcc),
                                ("C:\\VS\\bin\\cl.exe /c a.cpp", msvc),
                                ('"C:\\Program Files\\VS\\CL.EXE" /c a.cpp', msvc),
                                ("C:/LLVM/bin/clang-cl.exe /c a.cpp", msvc), ("clang --driver-mode=cl /c a.cpp", msvc),
                                ("/opt/cl/bin/clang++ -c a.cpp", gcc)):
            with self.subTest(command=command):
                self.assertEqual(Compile("/b", command).extra_args(into), wanted)

    def test_a_source_of_the_forks_is_held_to_its_checks_too_in_one_argument(self):
        into = Path("/scratch/0.d")
        self.assertEqual(Compile("/b", "clang++ -c a.cpp", fork=True).extra_args(into)[-1],
                         "--checks=google-default-arguments")
        self.assertEqual(Compile("/b", "cl.exe /c a.cpp", fork=True).extra_args(into)[1:],
                         ["--checks=google-default-arguments,-bugprone-exception-escape,"
                          "-readability-inconsistent-declaration-parameter-name"])
        self.assertNotEqual(tidycache.command_digest(Compile("/b", "c++", fork=True)),
                            tidycache.command_digest(Compile("/b", "c++")), "a run under other checks is another run")

    def test_an_msvc_flag_clang_cl_does_not_take_is_said_as_clang_says_it(self):
        into = Path("/scratch/0.d")
        written = f"--extra-arg=/clang:-Wp,-MD,{into}"
        off = "--checks=-bugprone-exception-escape,-readability-inconsistent-declaration-parameter-name"
        self.assertEqual(Compile("/b", "cl.exe /O2 /arch:SSE4.2 /c a.cpp").extra_args(into),
                         [written, "--extra-arg=/clang:-march=x86-64-v2", off])
        # Another `/arch:`, which clang-cl takes, and one GCC's driver is given, which is not MSVC's: as they are.
        self.assertEqual(Compile("/b", "cl.exe /arch:AVX2 /c a.cpp").extra_args(into), [written, off])
        self.assertEqual(Compile("/b", "clang++ /arch:SSE4.2 -c a.cpp").extra_args(into),
                         [f"--extra-arg=-Wp,-MD,{into}", "--extra-arg=-U_FORTIFY_SOURCE"])


class StoreTest(FolderTest):
    def test_what_is_saved_loads_as_it_was_and_another_layout_or_clang_tidy_loads_as_nothing(self):
        store = self.folder / "tidy-clean.json"
        self.assertEqual(tidycache.load(store), {}, "no store is no clean run")
        shared = Read("/s/shared.hpp", "d0")
        held = {"/s/b.cpp": Remembered("c2", (Read("/s/b.cpp", "d2"), shared)),
                "/s/a.cpp": Remembered("c1", (Read("/s/a.cpp", "d1"), shared))}
        tidycache.save(store, held)
        self.assertEqual(tidycache.load(store), held)
        self.assertEqual(store.read_text(encoding="utf-8").count("/s/shared.hpp"), 1, "a read written once")
        self.assertFalse(store.with_name(store.name + ".new").exists())
        tidycache.save(store, {})
        self.assertEqual(tidycache.load(store), {})

        tidycache.save(store, held)
        saved = json.loads(store.read_text(encoding="utf-8"))
        store.write_text(json.dumps({**saved, "format": tidycache.FORMAT - 1}), encoding="utf-8")
        self.assertEqual(tidycache.load(store), {})


class RememberTest(FolderTest):
    def test_a_clean_run_stands_until_a_read_changes_and_a_read_modified_since_the_start_keeps_it_out(self):
        source = self.write("src/a.cpp", "int a;")
        header = self.write("src/a.hpp", "#pragma once")
        other = self.write("src/b.cpp", "int b;")
        late = self.write("src/late.hpp", "#pragma once", modified_ns=2 * BEFORE_NS)
        compiles = {source: Compile("/build", "c++ -c a.cpp"), other: Compile("/build", "c++ -c b.cpp")}

        remembered = tidycache.remember(compiles, {source: [header], other: [late]}, started_ns=2 * BEFORE_NS)
        self.assertEqual(set(remembered), {source}, "late.hpp was written as the run started")
        reads = [read.path for read in remembered[source].reads]
        self.assertIn(source, reads)
        self.assertIn(header, reads)
        configuration = str(self.folder / "src" / ".clang-tidy")
        self.assertIn(Read(configuration, ABSENT), remembered[source].reads)
        self.assertEqual(reads, sorted(set(reads)))

        def stale(asked: dict[str, Compile]) -> tuple[int, dict[str, int]]:
            standing = tidycache.freshness(asked, remembered)
            self.assertEqual(len(standing.unchanged) + standing.ran_otherwise + standing.read_moved.total(),
                             len(set(asked) & set(remembered)), "each source asked stands or is stale, once")
            return standing.ran_otherwise, dict(standing.read_moved)

        self.assertEqual(tidycache.freshness(compiles, remembered).unchanged, {source})
        self.assertEqual(stale(compiles), (0, {}))
        # A source asked of no more is not answered.
        self.assertEqual(tidycache.freshness({other: compiles[other]}, remembered).unchanged, set())
        self.assertEqual(stale({other: compiles[other]}), (0, {}))
        self.assertEqual(tidycache.freshness({source: Compile("/build", "c++ -O3 -c a.cpp")}, remembered).unchanged,
                         set())
        self.assertEqual(stale({source: Compile("/build", "c++ -O3 -c a.cpp")}), (1, {}))

        self.write("src/a.hpp", "#pragma once // edited")
        self.assertEqual(tidycache.freshness(compiles, remembered).unchanged, set())
        self.assertEqual(stale(compiles), (0, {header: 1}), "the read that moved is named")
        self.write("src/a.hpp", "#pragma once")
        self.assertEqual(tidycache.freshness(compiles, remembered).unchanged, {source})
        self.write("src/.clang-tidy", "Checks: '-*'")
        self.assertEqual(stale(compiles), (0, {configuration: 1}), "a configuration that came to stand")
        Path(configuration).unlink()
        self.assertEqual(tidycache.freshness(compiles, remembered).unchanged, {source}, "and went again")

    def test_a_read_copied_in_with_its_old_modification_time_after_the_start_keeps_its_source_out(self):
        started = self.folder / "started"
        started.touch()
        started_ns = started.stat().st_mtime_ns
        # Written after the start, its modification time set to 2001 as `cp -p` would: its change time is now.
        source = self.write("a.cpp", "int a;")
        compiles = {source: Compile("/build", "c++ -c a.cpp")}
        self.assertEqual(tidycache.remember(compiles, {source: []}, started_ns), {})
        self.assertEqual(set(tidycache.remember(compiles, {source: []}, started_ns + 10**18)), {source})

    def test_a_read_gone_by_the_time_its_run_is_remembered_keeps_its_source_out(self):
        source = self.write("a.cpp", "int a;")
        compiles = {source: Compile("/build", "c++ -c a.cpp")}
        # A configuration that does not stand is a read like any other, and keeps nothing out.
        self.assertEqual(set(tidycache.remember(compiles, {source: []}, started_ns=2 * BEFORE_NS)), {source})
        self.assertEqual(tidycache.remember(compiles, {source: [str(self.folder / "gone.hpp")]}, 2 * BEFORE_NS), {})


if __name__ == "__main__":
    unittest.main()
