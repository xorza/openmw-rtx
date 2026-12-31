#pragma once

#include <cstdint>
#include <vector>

#include <components/common/language/result.hpp>
#include <components/nav/polygons/solidfield.hpp>

#include "builderror.hpp"

namespace Nav {
struct BuildSettings;
struct TileGeometry;

/// The solid ground of a tile and its border as columns of voxels: what every size's polygons are built from.
///
/// Without water, which stands at each walker's own depth.
class VoxelField {
public:
    VoxelField(SolidField field, std::vector<std::int32_t> landFloors, std::int32_t bottom, std::int32_t top);

    const SolidField& get() const { return mField; }

    /// Which voxel of the world the field's first is.
    std::int32_t getBottom() const { return mBottom; }

    /// The one past its last.
    std::int32_t getTop() const { return mTop; }

    bool holdsGround() const { return mField.getCount() != 0; }

    /// Whether `voxel` of the world is in the solid under the land there.
    bool isUnderLand(std::int32_t column, std::int32_t row, std::int32_t voxel) const;

private:
    SolidField mField;

    /// Which voxel of the field the land of each column begins at, row after row, less than nought for one without
    /// land. Empty where the tile has none.
    std::vector<std::int32_t> mLandFloors;
    std::int32_t mBottom;
    std::int32_t mTop;
};

Result<VoxelField, BuildError> fillVoxels(const TileGeometry& geometry, const BuildSettings& settings);
} // namespace Nav
