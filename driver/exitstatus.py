"""How a run of the harness ends: `RtxTool::ExitStatus` (`apps/rtxtool/model/exitstatus.hpp`), which a test holds
this to. A driver tells "the run broke" from "the run found a difference" by this and not by the report's words."""

from collections.abc import Iterable
from enum import IntEnum


class ExitStatus(IntEnum):
    PASSED = 0
    FAILED = 1
    REFUSED = 2
    DIFFERED = 3


# The worst first: a run that could not read its line, one that failed, one that found a difference, one that passed.
SEVERITY = (ExitStatus.REFUSED, ExitStatus.FAILED, ExitStatus.DIFFERED, ExitStatus.PASSED)

# The codes a harness ends with; any other, a signal's among them, is a run that broke.
KNOWN = frozenset(status.value for status in ExitStatus)


def worst(statuses: Iterable[int]) -> int:
    """The worst of several runs' statuses, so a driver of many runs ends in the class its worst run did; a code no
    harness ends with reads as FAILED, and no run at all as PASSED."""
    statuses = list(statuses)
    if any(status not in KNOWN for status in statuses):
        return ExitStatus.FAILED
    return min(statuses, key=lambda status: SEVERITY.index(ExitStatus(status)), default=ExitStatus.PASSED)
