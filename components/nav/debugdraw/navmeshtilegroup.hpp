#pragma once

#include <cstdint>

#include <osg/ref_ptr>

class dtNavMesh;
struct dtMeshTile;

namespace osg {
class Group;
class StateSet;
} // namespace osg

namespace Nav {
struct BuildSettings;
struct DetourSettings;

enum NavMeshTileDrawFlags : std::uint8_t {
    NavMeshTileDrawFlagsOffMeshConnections = 1,
    NavMeshTileDrawFlagsClosedList = 1 << 1,
    NavMeshTileDrawFlagsColorTiles = 1 << 2,
    NavMeshTileDrawFlagsHeat = 1 << 3,
};

/// @param heat from nought to one, what `NavMeshTileDrawFlagsHeat` colours the tile by.
osg::ref_ptr<osg::Group> createNavMeshTileGroup(
    const dtNavMesh& navMesh,
    const dtMeshTile& meshTile,
    const BuildSettings& settings,
    const DetourSettings& detour,
    const osg::ref_ptr<osg::StateSet>& debugDrawStateSet,
    std::uint8_t flags,
    float heat
);
} // namespace Nav
