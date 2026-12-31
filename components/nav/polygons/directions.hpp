#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace Nav {
/// The four sides of a column, each a quarter turn from the one before: back a column, on a row, on a column, back a
/// row.
inline constexpr std::size_t sDirections = 4;

/// How many columns and rows on the column past each side is.
inline constexpr std::array<std::int32_t, sDirections> sAcross{ -1, 0, 1, 0 };
inline constexpr std::array<std::int32_t, sDirections> sDown{ 0, 1, 0, -1 };

/// The side `turns` quarter turns on from `direction`.
constexpr std::size_t turn(const std::size_t direction, const std::size_t turns) {
    return (direction + turns) % sDirections;
}
} // namespace Nav
