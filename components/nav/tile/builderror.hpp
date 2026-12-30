#pragma once

#include <cstdint>
#include <string_view>

namespace Nav {
/// Why a tile was not built. A tile with nothing to walk on is no failure, but an empty `TileMesh`.
enum class BuildError : std::uint8_t {
    OutOfMemory,

    /// The ground reaches further than voxels can be counted to.
    OutOfRange,

    /// More than the indices of a tile can name.
    TooManyPolygons,

    RecastFailed,
};

std::string_view nameOf(BuildError error);
} // namespace Nav
