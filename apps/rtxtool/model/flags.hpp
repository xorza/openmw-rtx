#pragma once

#include <span>
#include <string>
#include <string_view>

#include <components/vitals/flag.hpp>

namespace RtxTool {
/// The flags a line (`--fail-on`) or a file of expected findings may name: the program's own list of every one that its
/// libraries raise, as no library knows the others'.
using FlagList = std::span<const Vitals::Flag* const>;

/// The flag called `name`, or null.
const Vitals::Flag* flagNamed(FlagList flags, std::string_view name);

/// Every flag of `weight` as `--fail-on` spells it, comma separated: what its help lists.
std::string listFlags(FlagList flags, Vitals::Weight weight);
} // namespace RtxTool
