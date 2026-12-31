#pragma once

#include <span>

#include <components/common/language/result.hpp>
#include <components/nav/graph/graphtile.hpp>

#include "builderror.hpp"
#include "tileposition.hpp"

namespace Nav {
struct AgentVoxels;
struct BuildSettings;
struct Link;
class TileMesh;

/// The tile `mesh` makes at `position` for walkers of `size`, with those of `links` that start in it. `mesh` has
/// something to walk on.
Result<GraphTile, BuildError> makeGraphTile(
    const TileMesh& mesh,
    std::span<const Link> links,
    const AgentVoxels& size,
    const TilePosition& position,
    const BuildSettings& settings
);
} // namespace Nav
