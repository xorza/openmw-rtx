#pragma once

#include <span>

#include <components/common/language/result.hpp>

#include "builderror.hpp"
#include "tilemesh.hpp"

namespace Nav {
struct AgentVoxels;
struct BuildSettings;
struct WaterPlane;
class VoxelField;

/// The polygons a walker of `size` has on the ground of `field` and in `water`.
Result<TileMesh, BuildError> buildPolygons(
    const VoxelField& field,
    std::span<const WaterPlane> water,
    const AgentVoxels& size,
    const BuildSettings& settings
);
} // namespace Nav
