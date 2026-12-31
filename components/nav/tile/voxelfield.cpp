#include "voxelfield.hpp"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <span>
#include <utility>
#include <vector>

#include <osg/Vec3f>

#include <components/nav/polygons/rasterize.hpp>
#include <components/nav/polygons/solidbuilder.hpp>
#include <components/nav/polygons/solidfield.hpp>

#include "buildsettings.hpp"
#include "recastparams.hpp"
#include "tilegeometry.hpp"

namespace Nav {
static_assert(AreaType_null == 0);

VoxelField::VoxelField(
    SolidField field,
    std::vector<std::int32_t> landFloors,
    const std::int32_t bottom,
    const std::int32_t top
)
    : mField(std::move(field))
    , mLandFloors(std::move(landFloors))
    , mBottom(bottom)
    , mTop(top) {}

bool VoxelField::isUnderLand(const std::int32_t column, const std::int32_t row, const std::int32_t voxel) const {
    if (mLandFloors.empty()) {
        return false;
    }
    const std::int32_t floor = mLandFloors[mField.mShape.getColumn(column, row)];
    return floor >= 0 && voxel - mBottom < floor;
}

Result<VoxelField, BuildError> fillVoxels(const TileGeometry& geometry, const BuildSettings& settings) {
    const float scale = settings.mRecastScaleFactor;

    // The polygons' height is the second axis.
    std::vector<osg::Vec3f> corners;
    corners.reserve(geometry.mVertices.size());
    float lowest = 0.0f;
    float highest = 0.0f;
    for (const osg::Vec3f& vertex : geometry.mVertices) {
        const osg::Vec3f corner(vertex.x() * scale, vertex.z() * scale, vertex.y() * scale);
        if (!(std::abs(corner.x()) < sCoordinateMost) || !(std::abs(corner.y()) < sCoordinateMost)
            || !(std::abs(corner.z()) < sCoordinateMost)) {
            return Err{ BuildError::OutOfRange };
        }
        lowest = corners.empty() ? corner.y() : std::min(lowest, corner.y());
        highest = corners.empty() ? corner.y() : std::max(highest, corner.y());
        corners.push_back(corner);
    }

    // On a whole voxel of the world, so that ground is cut the same whatever lies under it.
    const auto bottom = static_cast<std::int32_t>(std::floor(lowest / settings.mCellHeight));
    const std::int32_t top = static_cast<std::int32_t>(std::ceil(highest / settings.mCellHeight)) + 1;
    if (top - bottom > SolidField::sHeightMost) {
        return Err{ BuildError::OutOfRange };
    }
    const float border = static_cast<float>(settings.mBorderSize) * settings.mCellSize;
    const float side = static_cast<float>(settings.mTileSize) * settings.mCellSize;
    const std::int32_t across = settings.mTileSize + 2 * settings.mBorderSize;
    SolidBuilder solid(
        FieldShape{ .mAcross = across,
            .mRows = across,
            .mBorder = settings.mBorderSize,
            .mLeast = osg::Vec3f(-border, static_cast<float>(bottom) * settings.mCellHeight, -border),
            .mMost = osg::Vec3f(side + border, static_cast<float>(top + 1) * settings.mCellHeight, side + border),
            .mCellSide = settings.mCellSize,
            .mCellHeight = settings.mCellHeight }
    );
    if (geometry.mIndices.empty()) {
        return VoxelField(std::move(solid).finish(), {}, bottom, top);
    }

    std::vector<std::uint8_t> areas(geometry.mAreas.begin(), geometry.mAreas.end());
    const std::span<const std::int32_t> indices = geometry.mIndices;
    clearSteep(corners, indices, settings.mMaxSlope, areas);
    const TriangleView triangles{ .mCorners = corners, .mIndices = indices, .mAreas = areas };
    const std::int32_t climb = getClimbVoxels(settings);

    // The land by itself first, as only what lies under it is solid: under a floor of an object's there may be a room.
    const std::size_t land = geometry.mLandTriangles;
    assert(land <= areas.size());
    std::vector<std::int32_t> landFloors;
    if (land != 0) {
        rasterize(triangles.getFirst(land), climb, solid);
        landFloors = solid.getFloors();
    }
    rasterize(triangles.getAfter(land), climb, solid);
    return VoxelField(std::move(solid).finish(), std::move(landFloors), bottom, top);
}
} // namespace Nav
