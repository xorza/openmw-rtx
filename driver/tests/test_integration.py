import sys
import unittest
from pathlib import Path

from driver.integration import EXAMPLE_SUITE_REVISION, leak_checked, script_line
from driver.system import ROOT, read_text


class SuiteRevisionTest(unittest.TestCase):
    def test_the_tree_pins_one_full_revision_on_the_line_upstream_yml_rewrites(self):
        self.assertRegex(EXAMPLE_SUITE_REVISION, r"^[0-9a-f]{40}$")
        lines = read_text(ROOT / "driver" / "integration.py").splitlines()
        self.assertEqual(lines.count(f'EXAMPLE_SUITE_REVISION = "{EXAMPLE_SUITE_REVISION}"'), 1)


class ScriptLineTest(unittest.TestCase):
    def test_each_part_of_the_suite_is_handed_over_by_its_data_folder_in_the_pipelines_order(self):
        suite = Path("/suite")
        line = script_line(Path("/build/openmw"), Path("/build/out"), suite, ["--test_filter=findPath"])
        self.assertEqual(line, [
            sys.executable, ROOT / "scripts" / "integration_tests.py",
            "--omw", Path("/build/openmw"),
            "--workdir", Path("/build/out"),
            "--config", suite,
            "--data", suite / "game_template" / "data",
            "--data", suite / "example_animated_creature" / "data",
            "--data", suite / "the_hub" / "data",
            "--data", suite / "integration_tests" / "data",
            "--data", suite / "example_static_props" / "data",
            "--test_filter=findPath",
            ROOT / "scripts" / "data" / "integration_tests",
        ])


class LeakCheckTest(unittest.TestCase):
    def test_leaks_are_checked_under_the_null_backend_of_a_sanitized_run_alone(self):
        listed = f"suppressions={ROOT / 'cmake' / 'leaks.supp'}"
        null = {"OPENMW_RTX_BACKEND": "null"}
        asan = {"ASAN_OPTIONS": "detect_leaks=0"}
        self.assertEqual(leak_checked({**asan, **null}),
                         {**null, "ASAN_OPTIONS": "detect_leaks=0:detect_leaks=1", "LSAN_OPTIONS": listed})
        self.assertEqual(leak_checked({**asan, **null, "LSAN_OPTIONS": "report_objects=1"})["LSAN_OPTIONS"],
                         f"report_objects=1:{listed}")
        self.assertEqual(leak_checked(asan), asan)
        self.assertEqual(leak_checked(null), null)


if __name__ == "__main__":
    unittest.main()
