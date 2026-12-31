import contextlib
import io
import shutil
import tempfile
import unittest
from pathlib import Path
from unittest.mock import Mock, call, patch

from driver.package import (
    CONTAINER_DIR,
    GLIBC_FLOOR,
    LINUX_LIBRARIES,
    RELEASE_IMAGE,
    WINDOWS_LIBRARIES,
    _archive_windows,
    _ready_linux_programs,
    archive_stem,
    ShippedLibraries,
    archive,
    build_id,
    container_command,
    executables_in,
    glibc_versions,
    harness_files,
    installed_programs,
    needs_container,
    on_release_base,
    os_release,
    prune_empty,
    release_container,
    symbols,
)
from driver.system import ROOT, WINDOWS, Refusal


class GlibcTest(unittest.TestCase):
    def test_the_versions_a_binary_asks_are_read_as_numbers_and_compared_as_such(self):
        listed = ("0000000000000000      DF *UND*  0000000000000000 (GLIBC_2.2.5) memcpy\n"
                  "0000000000000000      DF *UND*  0000000000000000 (GLIBC_2.28) fcntl64\n"
                  "0000000000000000      DF *UND*  0000000000000000 (GLIBC_2.3.4) __memcpy_chk\n"
                  "0000000000000000      DF *UND*  0000000000000000 (GLIBCXX_3.4.30) _ZSt4cout\n")
        self.assertEqual(glibc_versions(listed), {(2, 2, 5), (2, 28), (2, 3, 4)})
        # 2.28 the newest, though 2.3.4 sorts after it as text.
        self.assertEqual(max(glibc_versions(listed)), GLIBC_FLOOR)
        self.assertGreater(max(glibc_versions(listed + "(GLIBC_2.34) pthread_yield\n")), GLIBC_FLOOR)
        self.assertEqual(glibc_versions(""), set())


class BuildIdTest(unittest.TestCase):
    CRASHPAD = ("Displaying notes found in: .note.crashpad.info\n"
                "  Owner                Data size \tDescription\n"
                "  Crashpad             0x00000008\tUnknown note type: (0x4f464e49)\n"
                "   description data: 84 bf 78 08 00 00 00 00 \n")

    @staticmethod
    def gnu(hex_id: str) -> str:
        return ("Displaying notes found in: .note.gnu.build-id\n"
                "  Owner                Data size \tDescription\n"
                f"  GNU                  0x{len(hex_id) // 2:08x}\tNT_GNU_BUILD_ID (unique build ID bitstring)\n"
                f"    Build ID: {hex_id}\n")

    def test_a_build_id_of_16_bytes_or_more_is_read_and_a_shorter_one_or_none_is_not(self):
        sha1 = "308fad3a18c1ac006c4b049cf3aa6755164c2b7f"
        self.assertEqual(build_id(self.CRASHPAD + self.gnu(sha1)), sha1)
        # 16 bytes, the most a Breakpad module ID takes, and the least that fills it.
        self.assertEqual(build_id(self.gnu(sha1[:32])), sha1[:32])
        # lld's `fast`, 8 bytes, which a dump pads with zeros.
        self.assertIsNone(build_id(self.gnu(sha1[:16])))
        # 26.11.3's programs: Crashpad's note and no build ID.
        self.assertIsNone(build_id(self.CRASHPAD))
        self.assertIsNone(build_id(""))

    def test_a_program_without_a_build_id_is_refused_by_name_before_anything_is_stripped(self):
        programs = [Path("/dist/openmw"), Path("/dist/openmw-launcher"), Path("/dist/openmw-wizard")]
        notes = {"openmw": self.gnu("308fad3a18c1ac006c4b049cf3aa6755164c2b7f"), "openmw-launcher": self.CRASHPAD,
                 "openmw-wizard": self.gnu("308fad3a18c1ac00")}

        def answer(command: list) -> str:
            return "(GLIBC_2.28) fcntl64\n" if command[0] == "objdump" else notes[Path(command[-1]).name]

        with (patch("driver.package.require", side_effect=lambda name, _why: name),
              patch("driver.package.executables_in", return_value=programs),
              patch("driver.package.output", side_effect=answer), patch("driver.package.run") as run):
            with self.assertRaises(Refusal) as refused:
                _ready_linux_programs(Path("/dist"))
            self.assertIn(": openmw-launcher, openmw-wizard;", str(refused.exception))
            run.assert_not_called()

            notes["openmw-launcher"] = notes["openmw-wizard"] = notes["openmw"]
            self.assertEqual(_ready_linux_programs(Path("/dist")), programs)
            run.assert_called_once_with(["strip", *programs])


class ReleaseBaseTest(unittest.TestCase):
    def test_almalinux_8_alone_builds_a_release_where_it_stands(self):
        alma = 'NAME="AlmaLinux"\nVERSION="8.10 (Cerulean Leopard)"\nID="almalinux"\nVERSION_ID="8.10"\n'
        self.assertEqual(os_release(alma)["VERSION_ID"], "8.10")
        self.assertEqual(os_release("# ID=fedora\nID='fedora'\n"), {"ID": "fedora"})
        self.assertTrue(on_release_base(alma))
        self.assertTrue(on_release_base('ID="almalinux"\nVERSION_ID="8.11"\n'), "a point release is the same base")
        for other in ('NAME="Fedora Linux"\nID=fedora\nVERSION_ID=44\n', 'ID="almalinux"\nVERSION_ID="9.6"\n',
                      'ID="almalinux"\nVERSION_ID="18.0"\n', 'NAME="Ubuntu"\nVERSION_ID="26.04"\nID=ubuntu\n', ""):
            with self.subTest(other=other):
                self.assertFalse(on_release_base(other))

        # A system with no os-release says nothing of itself, so it builds in the container.
        folder = Path(tempfile.mkdtemp())
        self.addCleanup(shutil.rmtree, folder)
        with patch("driver.package.OS_RELEASE", folder / "os-release"):
            self.assertTrue(needs_container())
            (folder / "os-release").write_text(alma)
            self.assertFalse(needs_container())

    def test_the_container_runs_omw_on_the_tree_with_its_own_build_and_cache(self):
        tree = f"{ROOT}:{ROOT}"
        build = f"{CONTAINER_DIR / 'release'}:{ROOT / 'out' / 'release'}"
        beside = ROOT.parent / f"{ROOT.name}-repository" / ".git"
        for common, expected in ((ROOT / ".git", [tree, build]), (beside, [tree, f"{beside}:{beside}", build])):
            with self.subTest(common=common), patch("driver.package.output", return_value=f"{common}\n"):
                command = container_command(
                    "/usr/bin/docker", ["python3", "omw", "archive", "v1"], "1000:1000", "release")
                self.assertEqual(command[:4], ["/usr/bin/docker", "run", "--rm", "--user"])
                self.assertEqual(command[command.index("--user") + 1], "1000:1000")
                volumes = [command[at + 1] for at, word in enumerate(command) if word == "--volume"]
                self.assertEqual(volumes, expected)
                self.assertEqual([command[at + 1] for at, word in enumerate(command) if word == "--env"],
                                 ["HOME=/tmp", f"CCACHE_DIR={CONTAINER_DIR / 'ccache'}"])
                self.assertEqual(command[command.index("--workdir") + 1], str(ROOT))
                self.assertEqual(command[-5:], [RELEASE_IMAGE, "python3", "omw", "archive", "v1"])

    @unittest.skipIf(WINDOWS, "the container is Linux's, and a volume parts its two paths at the colon of a drive")
    def test_every_folder_the_container_mounts_stands_before_docker_runs(self):
        out = Path(tempfile.mkdtemp())
        self.addCleanup(shutil.rmtree, out)
        with (patch("driver.package.CONTAINER_DIR", out / "container"), patch("driver.system.OUT", out),
              patch("driver.package.require", return_value="docker"), patch("driver.package.run"),
              patch("driver.package.user_and_group", return_value="1000:1000")):
            # Twice, as every run after the first finds them there.
            for _ in range(2):
                command = release_container("release").command(["true"])
                volumes = [command[at + 1] for at, word in enumerate(command) if word == "--volume"]
                self.assertIn(f"{out / 'container' / 'release'}:{out / 'release'}", volumes)
                folders = [folder for volume in volumes for folder in volume.split(":")]
                self.assertEqual([folder for folder in folders if not Path(folder).is_dir()], [])
                self.assertTrue((out / "container" / "ccache").is_dir(), "the compiler cache its environment names")


class ArchiveTest(unittest.TestCase):
    def setUp(self):
        self.dist = Path(tempfile.mkdtemp())
        self.addCleanup(shutil.rmtree, self.dist)

    def test_linux_packs_in_the_release_base_and_makes_the_symbols_outside_it(self):
        build = Mock(dir=ROOT / "out" / "release")
        for in_container, packed, made in ((True, [], [call(CONTAINER_DIR / "release", "rtx-v1")]),
                                           (False, [call(build, "rtx-v1")], [])):
            with (self.subTest(in_container=in_container), patch("driver.package.WINDOWS", False),
                  patch("driver.package.needs_container", return_value=in_container),
                  patch("driver.package.prepare_container") as container, patch("driver.package.run") as run,
                  patch("driver.package._archive_linux") as linux,
                  patch("driver.package.symbols") as symbol_store,
                  patch("driver.package.DIST", self.dist), contextlib.redirect_stderr(io.StringIO()) as said):
                self.assertEqual(archive(build, ["rtx-v1"]), 0)
                # Where it makes none, it says so.
                self.assertEqual("no symbols:" in said.getvalue(), not in_container)
                self.assertEqual(linux.call_args_list, packed)
                self.assertEqual(symbol_store.call_args_list, made)
                self.assertEqual(run.call_count, 1 if in_container else 0)
                if in_container:
                    container.return_value.command.assert_called_once_with(["python3", "omw", "archive", "rtx-v1"])
                # The container's own run builds; here, what the install carries and nothing else.
                self.assertEqual(build.build.call_args_list, [] if in_container else [call(["openmw-installed"])])
                build.build.reset_mock()

    def test_windows_packs_and_makes_its_symbols_from_its_own_build(self):
        build = Mock(dir=ROOT / "out" / "release")
        with (patch("driver.package.WINDOWS", True), patch("driver.package.needs_container") as needs,
              patch("driver.package._archive_windows") as windows, patch("driver.package.symbols") as symbol_store,
              patch("driver.package.DIST", self.dist)):
            self.assertEqual(archive(build, ["rtx-v1"]), 0)
        needs.assert_not_called()
        # What the install carries and nothing else: no test, benchmark or harness is linked for a release.
        self.assertEqual(build.build.call_args_list, [call(["openmw-installed"])])
        self.assertEqual(windows.call_args_list, [call(build, "rtx-v1")])
        self.assertEqual(symbol_store.call_args_list, [call(ROOT / "out" / "release", "rtx-v1")])

    def test_windows_installs_into_a_folder_of_the_archives_name_and_leaves_no_empty_one(self):
        build = Mock(dir=ROOT / "out" / "release")

        def install(_build, prefix: Path) -> None:
            for name in ("openmw.exe", "openmw-wer.dll", "share/doc/README.md"):
                (prefix / name).parent.mkdir(parents=True, exist_ok=True)
                (prefix / name).write_text("x")
            (prefix / "resources" / "empty").mkdir(parents=True)

        with patch("driver.package.install", side_effect=install) as installed, patch("driver.package.DIST", self.dist):
            _archive_windows(build, "rtx-v1")
        self.assertEqual(installed.call_args_list, [call(build, self.dist / "OpenMW-RTX-1-windows-x64")])
        self.assertEqual([path.name for path in self.dist.iterdir()], ["OpenMW-RTX-1-windows-x64"])
        self.assertFalse((self.dist / "OpenMW-RTX-1-windows-x64" / "resources").exists(), "an empty folder")

    def test_the_symbols_are_a_folder_of_the_archives_name_that_holds_the_last_build_alone(self):
        def dump(command: list, **_) -> None:
            store, program = command[2], command[3]
            (store / program.name / program.parent.name).mkdir(parents=True)

        store = self.dist / "OpenMW-RTX-1-symbols"
        for build in ("first", "second"):
            programs = [Path(build) / "openmw", Path(build) / "openmw-launcher"]
            with (patch("driver.package.installed_programs", return_value=programs) as installed,
                  patch("driver.package.deps.crash_tool", return_value="dump_syms"),
                  patch("driver.package.run", side_effect=dump) as run, patch("driver.package.DIST", self.dist)):
                symbols(Path(build), "rtx-v1")
            installed.assert_called_once_with(Path(build))
            self.assertEqual([command.args[0] for command in run.call_args_list],
                             [["dump_syms", "--store", store, program] for program in programs])
            self.assertEqual(sorted(path.relative_to(store).as_posix() for path in store.glob("*/*")),
                             [f"openmw-launcher/{build}", f"openmw/{build}"])

    def test_an_archive_is_named_after_the_fork_and_the_version_past_the_tags_prefix(self):
        self.assertEqual(archive_stem("rtx-v0.5.1"), "OpenMW-RTX-0.5.1")
        self.assertEqual(archive_stem("rtx-v0.5.1-12-gabc1234"), "OpenMW-RTX-0.5.1-12-gabc1234")
        self.assertEqual(archive_stem("master"), "OpenMW-RTX-master", "a name of no tag stands as it is")

    def test_an_unnamed_archive_is_named_after_the_nearest_release_tag(self):
        build = Mock(dir=ROOT / "out" / "release")
        with (patch("driver.package.WINDOWS", False), patch("driver.package.needs_container", return_value=False),
              patch("driver.package._archive_linux") as linux, patch("driver.package.symbols"),
              patch("driver.package.output", return_value="rtx-v0.4.5-61-g4672dda43b\n") as described,
              patch("driver.package.DIST", self.dist), contextlib.redirect_stderr(io.StringIO())):
            archive(build, [])
        self.assertEqual(described.call_args.args[0][-4:], ["--tags", "--match", "rtx-v*", "--always"])
        self.assertEqual(linux.call_args, call(build, "rtx-v0.4.5-61-g4672dda43b"))


class InstallTest(unittest.TestCase):
    def setUp(self):
        self.root = Path(tempfile.mkdtemp())
        self.addCleanup(shutil.rmtree, self.root)

    def touch(self, name: str) -> None:
        (self.root / name).parent.mkdir(parents=True, exist_ok=True)
        (self.root / name).write_text("")

    def test_the_programs_are_the_system_s_executables_and_no_library_or_data_file(self):
        for name in ("openmw", "openmw.exe", "libosg.so.161", "openmw.cfg"):
            self.touch(name)
        for name in ("openmw", "libosg.so.161"):
            (self.root / name).chmod(0o755)
        self.assertEqual([path.name for path in executables_in(self.root)], ["openmw.exe"] if WINDOWS else ["openmw"])

    def test_the_installed_programs_are_those_the_install_manifest_names_and_no_other(self):
        with self.assertRaisesRegex(Refusal, "no install manifest"):
            installed_programs(self.root)
        programs = ("openmw.exe", "components-tests.exe") if WINDOWS else ("openmw", "components-tests")
        for name in programs:
            self.touch(name)
            (self.root / name).chmod(0o755)
        self.touch("openmw.cfg")
        # The manifest names what the install wrote under its prefix, a data file among them, in either system's
        # separators.
        (self.root / "install_manifest_game.txt").write_text(
            f"/prefix/usr/bin/{programs[0]}\nC:\\prefix\\openmw.cfg\n/prefix/usr/share/doc/README.md\n")
        self.assertEqual([path.name for path in installed_programs(self.root)], [programs[0]])
        (self.root / "install_manifest_game.txt").write_text("/prefix/usr/share/doc/README.md\n")
        with self.assertRaisesRegex(Refusal, "carried none of its programs"):
            installed_programs(self.root)

    def test_the_harness_files_are_named_wherever_they_land_and_the_games_are_not(self):
        for name in ("openmw.exe", "openmw-rtxtool", "rtx-gpu-tests.exe", "resources/lua_libs/util.lua",
                     "resources/vfs/scripts/a.lua", "rtxtool/views.cfg", "rtxtool/expected/mfr.cfg",
                     "resources/rtx/views.cfg", "resources/rtx/shaders-driver-cache/abc/entry",
                     "resources/rtx/shaders-census/a.spv", "test-output/crash-matrix/abort/log.txt"):
            self.touch(name)
        self.assertEqual(harness_files(self.root), [
            "openmw-rtxtool",
            "resources/rtx/shaders-census/a.spv",
            "resources/rtx/shaders-driver-cache/abc/entry",
            "resources/rtx/views.cfg",
            "rtx-gpu-tests.exe",
            "rtxtool/expected/mfr.cfg",
            "rtxtool/views.cfg",
            "test-output/crash-matrix/abort/log.txt",
        ])

    def test_an_archive_holds_the_libraries_it_ships_and_no_other_and_a_folder_counts_for_nothing(self):
        # Linux's, with a system of the test's own in place of the release base's folders, which a desk's
        # system would otherwise answer for.
        self.assertEqual(LINUX_LIBRARIES.system, (Path("/usr/lib64"), Path("/lib64")))
        system = self.root / "system"
        linux = ShippedLibraries(LINUX_LIBRARIES.pattern, LINUX_LIBRARIES.names, (self.root / "elsewhere", system))
        self.assertEqual(linux.mismatch(self.root), ["no usr/lib/libvulkan.so.1"])
        self.touch("usr/lib/libvulkan.so.1")
        self.assertEqual(linux.mismatch(self.root), [])
        # One linuxdeploy brought along, which the static build should have linked in.
        self.touch("usr/lib/libosg.so.161")
        self.assertEqual(linux.mismatch(self.root), ["usr/lib/libosg.so.161 beside them"])
        with self.assertRaisesRegex(Refusal, "libosg.so.161 beside them"):
            linux.refuse_mismatch(self.root)
        # The system's own, by name in one of its folders, rides along; a name with no system copy does not.
        self.touch("usr/lib/libxcb-cursor.so.0")
        self.assertEqual(linux.mismatch(self.root),
                         ["usr/lib/libosg.so.161 beside them", "usr/lib/libxcb-cursor.so.0 beside them"])
        self.touch("system/libxcb-cursor.so.0")
        self.assertEqual(linux.mismatch(self.root), ["usr/lib/libosg.so.161 beside them"])
        # A folder by that name is no library.
        (self.root / "elsewhere" / "libosg.so.161").mkdir(parents=True)
        self.assertEqual(linux.mismatch(self.root), ["usr/lib/libosg.so.161 beside them"])

        (self.root / "openmw-wer.dll").mkdir()
        self.touch("Qt6Core.dll")
        self.touch("tls/qschannelbackend.dll")
        self.assertEqual(WINDOWS_LIBRARIES.mismatch(self.root), ["no openmw-wer.dll", "Qt6Core.dll beside them"])

        # The pattern decides what is a library: a plugin folder's own is, when the pattern reaches it.
        deep = ShippedLibraries("**/*.dll", ("Qt6Core.dll",), ())
        self.assertEqual(deep.mismatch(self.root), ["tls/qschannelbackend.dll beside them"])

    def test_pruning_takes_every_folder_without_a_file_and_keeps_the_rest(self):
        self.touch("resources/a.txt")
        (self.root / "rtxtool" / "vfs" / "scripts").mkdir(parents=True)
        (self.root / "test-output").mkdir()
        prune_empty(self.root)
        self.assertEqual(sorted(p.relative_to(self.root).as_posix() for p in self.root.rglob("*")),
                         ["resources", "resources/a.txt"])


if __name__ == "__main__":
    unittest.main()
