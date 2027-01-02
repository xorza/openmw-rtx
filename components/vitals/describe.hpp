#pragma once

#include <string>
#include <vector>

#include "figure.hpp"

namespace Vitals {
struct Block;

/// `value` with its unit and three digits, as `310 MiB`, and a `Total`'s rate as `90 MiB/s`.
std::string describeValue(double value, Unit unit, Kind kind);

/// **The last minute of a block in words**, a line each and none where there is nothing to say: the figures a limit
/// judges, then the memory that moved most, and what was flagged, the gravest first. `block` is a copy, which nobody
/// writes.
void describe(const Block& block, std::vector<std::string>& into);

/// The history of a block as a table of text, a line a moment and a column a figure, apart by tabs: the minutes
/// the seconds do not reach back to, then the seconds. `block` is a copy, which nobody writes.
void describeHistory(const Block& block, std::string& into);
} // namespace Vitals
