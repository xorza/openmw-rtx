#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace Crash {
class SharedPage;

/// The minidump stream the monitor writes the board's history into, as a table of text, so that no second reader has to
/// know a block's layout.
inline constexpr std::uint32_t sHistoryStream = 0x4F4D5702;

/// What the game's board says of its last minute, a line each, the user's home written `~` wherever one spells it. None
/// where the game made no board, or wrote nothing to it.
std::vector<std::string> describeVitals(const SharedPage& page);

/// The board's history as a table of text, or empty as `describeVitals` is.
std::string describeVitalsHistory(const SharedPage& page);
} // namespace Crash
