import unittest

from driver.listing import misplaced_checks, unlisted


class UnlistedTest(unittest.TestCase):
    def test_a_source_no_build_compiles_is_named_unless_a_rule_excuses_it(self):
        tracked = [
            "apps/openmw/engine.cpp",
            "apps/openmw/forgotten.cpp",
            "components/misc/rng.cpp",
            "components/misc/forgotten.cpp",
            "components/misc/rng.hpp",
            "components/platform/processposix.cpp",
            "components/platform/processwin32.cpp",
            "apps/openmw/countslinux.cpp",
            "apps/openmw/countsnone.cpp",
            "components/toutf8/geniconv.cpp",
            "apps/wizard/installationpage.cpp",
            "components/files/linuxpath.cpp",
            "components/files/windowspath.cpp",
            "extern/oics/tinyxml.cpp",
        ]
        # A file nothing compiled is forgotten, a header is no source, and the generator and the other system's
        # half of a pair are excused: `linux` against `none`, the wizard's unshield half on Windows, and the other
        # system's upstream-named path file.
        forgotten = ["apps/openmw/forgotten.cpp", "components/misc/forgotten.cpp"]
        wizard = "apps/wizard/installationpage.cpp"
        for windows, own, counts, paths in (
                (False, "components/platform/processposix.cpp", "apps/openmw/countslinux.cpp",
                 "components/files/linuxpath.cpp"),
                (True, "components/platform/processwin32.cpp", "apps/openmw/countsnone.cpp",
                 "components/files/windowspath.cpp")):
            with self.subTest(windows=windows):
                compiled = {"apps/openmw/engine.cpp", "apps/wizard/main.cpp", "components/misc/rng.cpp", own, counts,
                            paths}
                unshield = [] if windows else [wizard]
                self.assertEqual(unlisted(tracked, compiled, windows, "debug"), sorted([*forgotten, *unshield]))
                self.assertEqual(unlisted(tracked, compiled - {own}, windows, "debug"),
                                 sorted([*forgotten, *unshield, own]))
                self.assertEqual(unlisted(tracked, compiled - {counts}, windows, "debug"),
                                 sorted([*forgotten, *unshield, counts]))
                self.assertEqual(unlisted(tracked, compiled - {paths}, windows, "debug"),
                                 sorted([*forgotten, *unshield, paths]))

    def test_a_source_one_flavour_compiles_is_excused_in_every_other(self):
        lookup = "components/platform/tsanlookuplinux.cpp"
        tracked = ["components/misc/rng.cpp", lookup]
        compiled = {"components/misc/rng.cpp"}
        # ThreadSanitizer's flavour owes the file, and no other flavour does; Windows has none of it by its name.
        self.assertEqual(unlisted(tracked, compiled, False, "tsan"), [lookup])
        self.assertEqual(unlisted(tracked, compiled | {lookup}, False, "tsan"), [])
        for flavour in ("debug", "release", "asan"):
            with self.subTest(flavour=flavour):
                self.assertEqual(unlisted(tracked, compiled, False, flavour), [])
        self.assertEqual(unlisted(tracked, compiled, True, "debug"), [])

    def test_the_disk_s_tests_are_owed_on_linux_without_a_sanitizer(self):
        disk = "apps/components_tests/failingdisk/sweep.cpp"
        for windows, flavour, owed in ((False, "debug", [disk]), (False, "release", [disk]), (False, "asan", []),
                                       (False, "tsan", []), (True, "debug", [])):
            with self.subTest(windows=windows, flavour=flavour):
                self.assertEqual(unlisted([disk], set(), windows, flavour), owed)


class MisplacedChecksTest(unittest.TestCase):
    def test_the_checks_reach_the_tree_s_sources_and_no_third_party_s(self):
        root = "/tree"
        database = [
            {"file": "/tree/components/misc/rng.cpp",
             "command": "c++ -Wall -Wzero-as-null-pointer-constant -c rng.cpp"},
            {"file": "/tree/apps/openmw/engine.cpp", "arguments": ["cl", "/W4", "/w14855", "/c", "engine.cpp"]},
            {"file": "/tree/apps/openmw/main.cpp", "command": "c++ -Wall -Wextra -c main.cpp"},
            {"file": "/tree/extern/oics/tinyxml.cpp", "command": "c++ -c tinyxml.cpp"},
            {"file": "/tree/extern/Base64/base64.cpp", "command": "c++ -Wzero-as-null-pointer-constant -c base64.cpp"},
            {"file": "/tree/build-full/_deps/sdl3-src/src/SDL.c", "command": "cc -c SDL.c"},
            {"file": "/tree/build-full/fetched/yaml-cpp/src/node.cpp",
             "command": "c++ -Wzero-as-null-pointer-constant -c node.cpp"},
            {"file": "/tree/build-full/components/osgpluginchecker.cpp",
             "command": "c++ -Wzero-as-null-pointer-constant -c x.cpp"},
            {"file": "/elsewhere/fetched/zlib.c", "command": "cc -Wzero-as-null-pointer-constant -c zlib.c"},
        ]
        # `-Wall -Wextra` is not the checks, which a third party's build adds too: their mark is
        # `-Wzero-as-null-pointer-constant`, or `/w14855`. A source a first-party target generates into the
        # build is neither.
        self.assertEqual(misplaced_checks(database, root), [
            "../elsewhere/fetched/zlib.c: a third party's, compiled with the tree's checks",
            "apps/openmw/main.cpp: compiled without the tree's checks",
            "build-full/fetched/yaml-cpp/src/node.cpp: a third party's, compiled with the tree's checks",
            "extern/Base64/base64.cpp: a third party's, compiled with the tree's checks",
        ])


if __name__ == "__main__":
    unittest.main()
