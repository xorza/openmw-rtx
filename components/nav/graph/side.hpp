#pragma once

#include <cstdint>

#include <osg/Vec2i>

namespace Nav {
/// The sides of a tile, a quarter of a turn apart: 0 is towards greater x, 1 towards greater z.
inline constexpr std::uint8_t sSides = 4;

/// Inside the tile.
inline constexpr std::uint8_t sNoSide = 0xff;

constexpr std::uint8_t getOpposite(const std::uint8_t side) {
    return static_cast<std::uint8_t>((side + sSides / 2) % sSides);
}

/// Whether the border on `side` runs along z.
constexpr bool runsAlongZ(const std::uint8_t side) {
    return side % 2 == 0;
}

/// The way to the tile past `side`.
inline osg::Vec2i getStep(const std::uint8_t side) {
    constexpr std::int8_t x[]{ 1, 0, -1, 0 };
    constexpr std::int8_t y[]{ 0, 1, 0, -1 };
    return { x[side], y[side] };
}
} // namespace Nav
