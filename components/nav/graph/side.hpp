#pragma once

#include <cstdint>

#include <osg/Vec2i>

namespace Nav {
/// The sides of a tile, an eighth of a turn apart: 0 is towards greater x, 2 towards greater z. The odd ones are the
/// corners between.
inline constexpr std::uint8_t sSides = 8;

/// Inside the tile.
inline constexpr std::uint8_t sNoSide = 0xff;

constexpr std::uint8_t getOpposite(const std::uint8_t side) {
    return static_cast<std::uint8_t>((side + sSides / 2) % sSides);
}

/// Whether the border on `side`, no corner, runs along z.
constexpr bool runsAlongZ(const std::uint8_t side) {
    return side % 4 == 0;
}

/// The way to the tile past `side`.
inline osg::Vec2i getStep(const std::uint8_t side) {
    constexpr std::int8_t x[]{ 1, 1, 0, -1, -1, -1, 0, 1 };
    constexpr std::int8_t y[]{ 0, 1, 1, 1, 0, -1, -1, -1 };
    return { x[side], y[side] };
}
} // namespace Nav
