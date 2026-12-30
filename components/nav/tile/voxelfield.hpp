#pragma once

#include <cstdint>
#include <memory>

#include <components/misc/result.hpp>

#include "builderror.hpp"

struct rcHeightfield;

namespace Nav {
struct BuildSettings;
struct TileGeometry;

/// The solid ground of a tile and its border as Recast's columns of voxels: what every size's polygons are built from.
///
/// Unfiltered and without water, as a filter needs a walker's height and water stands at each walker's own depth.
class VoxelField {
public:
    VoxelField(std::unique_ptr<rcHeightfield> field, std::int32_t bottom, std::int32_t top);
    VoxelField(VoxelField&&) noexcept;
    VoxelField& operator=(VoxelField&&) noexcept;
    ~VoxelField();

    const rcHeightfield& get() const { return *mField; }

    /// Which voxel of the world the field's first is.
    std::int32_t getBottom() const { return mBottom; }

    /// The one past its last.
    std::int32_t getTop() const { return mTop; }

    bool holdsGround() const;

private:
    std::unique_ptr<rcHeightfield> mField;
    std::int32_t mBottom;
    std::int32_t mTop;
};

Result<VoxelField, BuildError> fillVoxels(const TileGeometry& geometry, const BuildSettings& settings);
} // namespace Nav
