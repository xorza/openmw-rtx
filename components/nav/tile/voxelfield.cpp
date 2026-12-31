#include "voxelfield.hpp"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>
#include <utility>
#include <vector>

#include <osg/Vec3f>

#include <components/nav/polygons/heightfield.hpp>
#include <components/nav/polygons/rasterize.hpp>

#include "buildsettings.hpp"
#include "recastparams.hpp"
#include "tilegeometry.hpp"

namespace Nav {
static_assert(AreaType_null == 0);

namespace {
/// Which voxel of the world the lowest span of each column begins at.
std::vector<std::int32_t> getFloors(const Heightfield& field, const std::int32_t bottom) {
    std::vector<std::int32_t> floors(field.getColumnCount(), std::numeric_limits<std::int32_t>::min());
    for (std::size_t column = 0; column < floors.size(); ++column) {
        if (const std::uint32_t first = field.getFirst(column); first != Heightfield::sNone) {
            floors[column] = bottom + static_cast<std::int32_t>(field.getSpan(first).mLower);
        }
    }
    return floors;
}
} // namespace

VoxelField::VoxelField(
    Heightfield field,
    std::vector<std::int32_t> landFloors,
    const std::int32_t bottom,
    const std::int32_t top
)
    : mField(std::move(field))
    , mLandFloors(std::move(landFloors))
    , mBottom(bottom)
    , mTop(top) {}

bool VoxelField::isUnderLand(const std::int32_t column, const std::int32_t row, const std::int32_t voxel) const {
    return !mLandFloors.empty() && voxel < mLandFloors[mField.getColumn(column, row)];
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
    const float border = static_cast<float>(settings.mBorderSize) * settings.mCellSize;
    const float side = static_cast<float>(settings.mTileSize) * settings.mCellSize;
    const std::int32_t across = settings.mTileSize + 2 * settings.mBorderSize;
    Heightfield field(
        FieldShape{ .mAcross = across,
            .mRows = across,
            .mLeast = osg::Vec3f(-border, static_cast<float>(bottom) * settings.mCellHeight, -border),
            .mMost = osg::Vec3f(side + border, static_cast<float>(top) * settings.mCellHeight, side + border),
            .mCellSide = settings.mCellSize,
            .mCellHeight = settings.mCellHeight }
    );
    if (geometry.mIndices.empty()) {
        return VoxelField(std::move(field), {}, bottom, top);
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
        rasterize(triangles.getFirst(land), climb, field);
        landFloors = getFloors(field, bottom);
    }
    rasterize(triangles.getAfter(land), climb, field);
    return VoxelField(std::move(field), std::move(landFloors), bottom, top);
}
} // namespace Nav
