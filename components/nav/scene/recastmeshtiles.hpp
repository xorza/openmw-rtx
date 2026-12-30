#pragma once

#include <map>
#include <memory>

#include <components/nav/tile/tileposition.hpp>

namespace Nav {
class RecastMesh;

using RecastMeshTiles = std::map<TilePosition, std::shared_ptr<RecastMesh>>;
} // namespace Nav
