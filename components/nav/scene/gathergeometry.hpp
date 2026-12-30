#pragma once

#include <components/nav/tile/tilegeometry.hpp>
#include <components/nav/tile/tileposition.hpp>

namespace Nav {
struct BuildSettings;
class RecastMesh;

/// What of `recastMesh` stands in the tile at `position` and its border.
TileGeometry gatherGeometry(const RecastMesh& recastMesh, const TilePosition& position, const BuildSettings& settings);
} // namespace Nav
