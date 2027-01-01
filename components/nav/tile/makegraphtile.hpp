#pragma once

#include <components/common/language/result.hpp>
#include <components/nav/graph/graphtile.hpp>

#include "builderror.hpp"
#include "tileposition.hpp"

namespace Nav {
struct AgentVoxels;
struct BuildSettings;
struct TileGeometry;
class TileBlock;

/// The tile `mesh`, built of `geometry`, makes at `position` for walkers of `size`, with those of its links that start
/// in the tile. `mesh` has something to walk on.
Result<GraphTile, BuildError> makeGraphTile(
    TileBlock mesh,
    const TileGeometry& geometry,
    const AgentVoxels& size,
    const TilePosition& position,
    const BuildSettings& settings
);
} // namespace Nav
