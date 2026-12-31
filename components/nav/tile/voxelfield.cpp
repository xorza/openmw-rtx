#include "voxelfield.hpp"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <utility>
#include <vector>

#include <Recast.h>
#include <RecastAlloc.h>

#include "buildsettings.hpp"
#include "recastcontext.hpp"
#include "recastparams.hpp"
#include "tilegeometry.hpp"

namespace Nav {
static_assert(AreaType_null == RC_NULL_AREA);
static_assert(AreaType_ground == RC_WALKABLE_AREA);

namespace {
/// Which voxel of the world the lowest span of each column begins at.
std::vector<std::int32_t> getFloors(const rcHeightfield& field, const std::int32_t bottom) {
    std::vector<std::int32_t> floors(
        static_cast<std::size_t>(field.width) * static_cast<std::size_t>(field.height),
        std::numeric_limits<std::int32_t>::min()
    );
    for (std::size_t column = 0; column < floors.size(); ++column) {
        if (const rcSpan* const span = field.spans[column]; span != nullptr) {
            floors[column] = bottom + static_cast<std::int32_t>(span->smin);
        }
    }
    return floors;
}
} // namespace

VoxelField::VoxelField(
    std::unique_ptr<rcHeightfield> field,
    std::vector<std::int32_t> landFloors,
    const std::int32_t bottom,
    const std::int32_t top
)
    : mField(std::move(field))
    , mLandFloors(std::move(landFloors))
    , mBottom(bottom)
    , mTop(top) {
    assert(mField != nullptr);
}

VoxelField::VoxelField(VoxelField&&) noexcept = default;
VoxelField& VoxelField::operator=(VoxelField&&) noexcept = default;
VoxelField::~VoxelField() = default;

bool VoxelField::holdsGround() const {
    return mField->pools != nullptr;
}

bool VoxelField::isUnderLand(const std::int32_t column, const std::int32_t row, const std::int32_t voxel) const {
    if (mLandFloors.empty()) {
        return false;
    }
    const std::size_t rows = static_cast<std::size_t>(row) * static_cast<std::size_t>(mField->width);
    return voxel < mLandFloors[rows + static_cast<std::size_t>(column)];
}

Result<VoxelField, BuildError> fillVoxels(const TileGeometry& geometry, const BuildSettings& settings) {
    RecastContext context(settings.mMaxLogLevel);
    const float scale = settings.mRecastScaleFactor;

    // As Recast has them: its height is the second axis.
    rcTempVector<float> vertices;
    if (!vertices.reserve(static_cast<rcSizeType>(3 * geometry.mVertices.size()))) {
        return Err{ BuildError::OutOfMemory };
    }
    float lowest = 0.0f;
    float highest = 0.0f;
    for (const osg::Vec3f& vertex : geometry.mVertices) {
        const float x = vertex.x() * scale;
        const float y = vertex.y() * scale;
        const float z = vertex.z() * scale;
        if (!(std::abs(x) < sCoordinateMost) || !(std::abs(y) < sCoordinateMost) || !(std::abs(z) < sCoordinateMost)) {
            return Err{ BuildError::OutOfRange };
        }
        lowest = vertices.empty() ? z : std::min(lowest, z);
        highest = vertices.empty() ? z : std::max(highest, z);
        vertices.push_back(x);
        vertices.push_back(z);
        vertices.push_back(y);
    }

    // On a whole voxel of the world, so that ground is cut the same whatever lies under it.
    const auto bottom = static_cast<std::int32_t>(std::floor(lowest / settings.mCellHeight));
    const std::int32_t top = static_cast<std::int32_t>(std::ceil(highest / settings.mCellHeight)) + 1;
    const float border = static_cast<float>(settings.mBorderSize) * settings.mCellSize;
    const float side = static_cast<float>(settings.mTileSize) * settings.mCellSize;
    const float least[3] = { -border, static_cast<float>(bottom) * settings.mCellHeight, -border };
    const float most[3] = { side + border, static_cast<float>(top) * settings.mCellHeight, side + border };

    auto field = std::make_unique<rcHeightfield>();
    const std::int32_t across = settings.mTileSize + 2 * settings.mBorderSize;
    if (!rcCreateHeightfield(&context, *field, across, across, least, most, settings.mCellSize, settings.mCellHeight)) {
        return Err{ BuildError::OutOfMemory };
    }
    if (geometry.mIndices.empty()) {
        return VoxelField(std::move(field), {}, bottom, top);
    }

    rcTempVector<std::uint8_t> areas;
    if (!areas.reserve(static_cast<rcSizeType>(geometry.mAreas.size()))) {
        return Err{ BuildError::OutOfMemory };
    }
    for (const AreaType area : geometry.mAreas) {
        areas.push_back(area);
    }
    const auto vertexCount = static_cast<std::int32_t>(geometry.mVertices.size());
    const auto triangleCount = static_cast<std::int32_t>(geometry.mAreas.size());
    rcClearUnwalkableTriangles(
        &context, settings.mMaxSlope, vertices.data(), vertexCount, geometry.mIndices.data(), triangleCount,
        areas.data()
    );
    const auto fill = [&](const std::int32_t first, const std::int32_t count) {
        return rcRasterizeTriangles(
            &context, vertices.data(), vertexCount, geometry.mIndices.data() + 3 * static_cast<std::ptrdiff_t>(first),
            areas.data() + first, count, *field, getClimbVoxels(settings)
        );
    };
    // The land by itself first, as only what lies under it is solid: under a floor of an object's there may be a room.
    const auto landCount = static_cast<std::int32_t>(geometry.mLandTriangles);
    assert(landCount <= triangleCount);
    std::vector<std::int32_t> landFloors;
    if (landCount != 0) {
        if (!fill(0, landCount)) {
            return Err{ BuildError::OutOfMemory };
        }
        landFloors = getFloors(*field, bottom);
    }
    if (!fill(landCount, triangleCount - landCount)) {
        return Err{ BuildError::OutOfMemory };
    }
    return VoxelField(std::move(field), std::move(landFloors), bottom, top);
}
} // namespace Nav
