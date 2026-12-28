import re
import unittest

from driver.exitstatus import ExitStatus, worst
from driver.system import ROOT, read_text


class ExitStatusTest(unittest.TestCase):
    def test_every_status_is_the_harness_own(self):
        text = read_text(ROOT / "apps" / "rtxtool" / "model" / "exitstatus.hpp")
        body = re.search(r"enum class ExitStatus : std::int32_t\s*\{(.*?)\};", text, re.S)
        self.assertIsNotNone(body)
        stated = {name.upper(): int(value) for name, value in re.findall(r"^\s*(\w+) = (\d+),", body.group(1), re.M)}
        self.assertEqual(stated, {status.name: status.value for status in ExitStatus})

    def test_the_worst_status_is_a_refusal_then_a_failure_then_a_difference(self):
        self.assertEqual(worst([0, 3, 1]), ExitStatus.FAILED)
        self.assertEqual(worst([0, 2, 1]), ExitStatus.REFUSED)
        self.assertEqual(worst([0, 3]), ExitStatus.DIFFERED)
        self.assertEqual(worst([0, 0]), ExitStatus.PASSED)
        self.assertEqual(worst([0, -11]), ExitStatus.FAILED, "a crash's signal is a failure")
        self.assertEqual(worst([2, 139]), ExitStatus.FAILED, "a run that broke is no refusal")
        self.assertEqual(worst(status for status in (3, 0)), ExitStatus.DIFFERED, "any iterable, read once")
        self.assertEqual(worst([]), ExitStatus.PASSED)
