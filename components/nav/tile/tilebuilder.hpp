#pragma once

#include <span>

#include <components/common/language/result.hpp>
#include <components/nav/polygons/openfield.hpp>
#include <components/nav/polygons/solidbuilder.hpp>

#include "builderror.hpp"
#include "buildsettings.hpp"
#include "tilemesh.hpp"
#include "voxelfield.hpp"

namespace Nav {
struct AgentVoxels;
struct TileGeometry;
struct WaterPlane;

/// Keeps working memory across the tiles of a place and the walkers on each tile.
class TileBuilder {
public:
    explicit TileBuilder(const BuildSettings& settings)
        : mSettings(settings) {}

    Result<VoxelField, BuildError> fillVoxels(const TileGeometry& geometry);

    Result<TileMesh, BuildError> buildPolygons(
        const VoxelField& field,
        std::span<const WaterPlane> water,
        const AgentVoxels& size
    );

private:
    BuildSettings mSettings;
    SolidBuilder mSolid;
    OpenField mOpen;

    Result<TileMesh, BuildError> buildGround(const SolidField& solid, const WalkerShape& walker);
};
} // namespace Nav
