#pragma once

#include <optional>
#include <string_view>

namespace Vitals {
class Board;
}

namespace TestingOpenMW {
/// What the figure `name` stands at on `board`, and nothing where nobody has set it yet. A board without one of that
/// name fails the test.
std::optional<double> figureOf(const Vitals::Board& board, std::string_view name);
} // namespace TestingOpenMW
