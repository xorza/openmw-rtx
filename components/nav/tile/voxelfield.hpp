#pragma once

#include <cstdint>
#include <vector>

#include <components/misc/result.hpp>
#include <components/nav/polygons/heightfield.hpp>

#include "builderror.hpp"

namespace Nav {
struct BuildSettings;
struct TileGeometry;

/// The solid ground of a tile and its border as columns of voxels: what every size's polygons are built from.
///
/// Unfiltered and without water, as a filter needs a walker's height and water stands at each walker's own depth.
class VoxelField {
public:
    VoxelField(Heightfield field, std::vector<std::int32_t> landFloors, std::int32_t bottom, std::int32_t top);

    const Heightfield& get() const { return mField; }

    /// Which voxel of the world the field's first is.
    std::int32_t getBottom() const { return mBottom; }

    /// The one past its last.
    std::int32_t getTop() const { return mTop; }

    bool holdsGround() const { return !mField.isEmpty(); }

    /// Whether `voxel` of the world is in the solid under the land there.
    bool isUnderLand(std::int32_t column, std::int32_t row, std::int32_t voxel) const;

private:
    Heightfield mField;

    /// Which voxel of the world the land of each column begins at, row after row, below any for one without land. Empty
    /// where the tile has none.
    std::vector<std::int32_t> mLandFloors;
    std::int32_t mBottom;
    std::int32_t mTop;
};

Result<VoxelField, BuildError> fillVoxels(const TileGeometry& geometry, const BuildSettings& settings);
} // namespace Nav
