#pragma once

#include <cstdint>

#include <components/nav/polygons/solidbuilder.hpp>
#include <components/nav/polygons/solidfield.hpp>

namespace Nav {
/// The solid ground of a tile and its border as columns of voxels: what every size's polygons are built from.
///
/// Without water, which stands at each walker's own depth.
class VoxelField {
public:
    VoxelField(SolidField field, SolidBuilder::Floors land, std::int32_t bottom, std::int32_t top);

    const SolidField& get() const { return mField; }

    /// Which voxel of the world the field's first is.
    std::int32_t getBottom() const { return mBottom; }

    /// The one past its last.
    std::int32_t getTop() const { return mTop; }

    bool holdsGround() const { return mField.getCount() != 0; }

    bool hasLandEverywhere() const { return mLand.mComplete; }

    /// Whether `voxel` of the world is in the solid under the land there.
    bool isUnderLand(std::int32_t column, std::int32_t row, std::int32_t voxel) const;

private:
    SolidField mField;

    SolidBuilder::Floors mLand;
    std::int32_t mBottom;
    std::int32_t mTop;
};
} // namespace Nav
