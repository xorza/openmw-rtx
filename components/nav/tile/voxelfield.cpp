#include "voxelfield.hpp"

#include <algorithm>
#include <cstdint>
#include <utility>

#include <components/nav/polygons/solidbuilder.hpp>
#include <components/nav/polygons/solidfield.hpp>

namespace Nav {
VoxelField::VoxelField(SolidField field, SolidBuilder::Floors land, const std::int32_t bottom, const std::int32_t top)
    : mField(std::move(field))
    , mLand(std::move(land))
    , mBottom(bottom)
    , mTop(top) {}

bool VoxelField::isUnderLand(const std::int32_t column, const std::int32_t row, const std::int32_t voxel) const {
    if (mLand.mStarts.empty()) {
        return false;
    }
    const std::int32_t floor = mLand.mStarts[mField.mShape.getColumn(column, row)];
    const std::int64_t relative = std::int64_t{ voxel } - mBottom;
    return std::max<std::int64_t>(0, relative + 1) < floor;
}
} // namespace Nav
