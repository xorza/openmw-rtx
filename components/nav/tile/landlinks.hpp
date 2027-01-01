#pragma once

#include <vector>

#include <components/nav/graph/graphtile.hpp>
#include <components/nav/types/areatype.hpp>

namespace Nav {
struct AgentVoxels;
struct BuildSettings;
struct TileGeometry;

/// How far across from a link's end of `area` its ground may lie.
float getLandingReach(const GraphTile& tile, AreaType area);

/// The ground `tile` has for those ends of `geometry`'s links that lie in it or in its border, for walkers of `size`
/// (`docs/navigator.md`, "A link's end joins the nearest ground it sees").
std::vector<GraphLanding> landLinks(
    const GraphTile& tile,
    const TileGeometry& geometry,
    const AgentVoxels& size,
    const BuildSettings& settings
);
} // namespace Nav
