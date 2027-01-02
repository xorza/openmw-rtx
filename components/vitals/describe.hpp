#pragma once

#include <chrono>
#include <string>
#include <vector>

#include "figure.hpp"

namespace Vitals {
struct Block;
struct Moment;

/// `value` with its unit and three digits, as `310 MiB`, and a `Total`'s rate as `90 MiB/s`.
std::string describeValue(double value, Unit unit, Kind kind);

/// **The last minute of a block in words**, a line each and none where there is nothing to say: the figures a limit
/// judges, then the memory that moved most, and what was flagged, the gravest first. `block` is a copy, which nobody
/// writes.
void describe(const Block& block, std::vector<std::string>& into);

/// The signs met in the ten seconds up to `end`, as the flags in `describe`'s words.
std::string describeSigns(const Block& block, std::chrono::steady_clock::time_point end);

/// How often each flag was raised over the whole session, with what it was last about. Nothing where no fault and no
/// cost was, as signs are not told alone.
std::string describeCounts(const Block& block);

/// What the game holds more of than at `early`, by over a tenth, what grew most first.
std::string describeGrowth(const Block& block, const Moment& early);

/// The history of a block as a table of text, a line a moment and a column a figure, apart by tabs: the minutes
/// the seconds do not reach back to, then the seconds. `block` is a copy, which nobody writes.
void describeHistory(const Block& block, std::string& into);
} // namespace Vitals
