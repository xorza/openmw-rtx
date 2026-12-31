#pragma once

#include <optional>

#include <osg/ref_ptr>

#include <components/nav/tile/tileposition.hpp>

namespace osg {
class Group;
class StateSet;
} // namespace osg

namespace Nav {
struct BuildSettings;
struct MeshQueries;

/// Draws the tile at `tile` as it is joined to those round it, coloured by its areas, or by `heat`, from nought to one,
/// where there is one. Null where the mesh has no such tile.
osg::ref_ptr<osg::Group> createNavMeshTileGroup(
    const MeshQueries& queries,
    const TilePosition& tile,
    const BuildSettings& settings,
    const osg::ref_ptr<osg::StateSet>& debugDrawStateSet,
    std::optional<float> heat
);
} // namespace Nav
