#pragma once

#include <cstdint>
#include <string_view>

namespace Nav {
/// Why a tile was not built. A tile with nothing to walk on is no failure, but an empty `TileMesh`, and running out of
/// memory is an exception.
enum class BuildError : std::uint8_t {
    /// The ground reaches further than voxels can be counted to.
    OutOfRange,

    /// More pieces of ground than fifteen bits can name.
    TooManyRegions,

    /// More corners of them than sixteen bits can.
    TooManyCorners,

    /// More than the indices of a tile can name.
    TooManyPolygons,
};

std::string_view nameOf(BuildError error);
} // namespace Nav
