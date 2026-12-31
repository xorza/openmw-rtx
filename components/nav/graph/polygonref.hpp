#pragma once

#include <cstdint>

namespace Nav {
/// A polygon of a `TileGraph`, by its tile's index, its own in the tile, and which of the tiles that index had it is:
/// one kept past its tile's removal is told from its successor's.
enum class PolygonRef : std::uint32_t { None = 0 };

/// The tile's index in the graph, and the polygon's in the tile.
struct PolygonIndices {
    std::uint32_t mTile = 0;
    std::uint32_t mPolygon = 0;
};
} // namespace Nav
