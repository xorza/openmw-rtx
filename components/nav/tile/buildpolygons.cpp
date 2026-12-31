#include "buildpolygons.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

#include <osg/Vec2f>

#include <components/nav/polygons/contours.hpp>
#include <components/nav/polygons/filters.hpp>
#include <components/nav/polygons/heightdetail.hpp>
#include <components/nav/polygons/heightfield.hpp>
#include <components/nav/polygons/openfield.hpp>
#include <components/nav/polygons/polygonmesh.hpp>
#include <components/nav/polygons/regions.hpp>

#include "agentvoxels.hpp"
#include "buildsettings.hpp"
#include "recastparams.hpp"
#include "tilegeometry.hpp"
#include "voxelfield.hpp"

namespace Nav {
static_assert(PolygonMesh::sCornersMost == TileMesh::sPolygonVertices);
static_assert(PolygonMesh::sNone == TileMesh::sNoVertex);

namespace {
/// The columns `[mBegin, mEnd)` of a side.
struct Columns {
    std::int32_t mBegin;
    std::int32_t mEnd;
};

/// Those that `min` to `max` touches, in the game's units from the tile's corner.
Columns getColumns(const float min, const float max, const std::int32_t across, const BuildSettings& settings) {
    const float perUnit = settings.mRecastScaleFactor / settings.mCellSize;
    const auto most = static_cast<float>(across);
    const auto border = static_cast<float>(settings.mBorderSize);
    return Columns{ .mBegin = static_cast<std::int32_t>(std::clamp(std::floor(min * perUnit) + border, 0.0f, most)),
        .mEnd = static_cast<std::int32_t>(std::clamp(std::ceil(max * perUnit) + border, 0.0f, most)) };
}

/// Which voxel of the world a walker of `size` stands on as it swims.
std::int32_t getSwimVoxel(const WaterPlane& plane, const AgentVoxels& size, const BuildSettings& settings) {
    const float level = plane.mLevel * settings.mRecastScaleFactor / settings.mCellHeight;
    return static_cast<std::int32_t>(std::floor(level)) - size.mSwimDepth;
}

/// A plane's water as a walker swims in it.
struct WaterSheet {
    /// Which voxel of the world the walker stands on.
    std::int32_t mVoxel;
    Columns mColumns;
    Columns mRows;
};

/// Whether some of `sheet` lies above the land.
bool isInTheOpen(const WaterSheet& sheet, const VoxelField& field) {
    for (std::int32_t row = sheet.mRows.mBegin; row < sheet.mRows.mEnd; ++row) {
        for (std::int32_t column = sheet.mColumns.mBegin; column < sheet.mColumns.mEnd; ++column) {
            if (!field.isUnderLand(column, row, sheet.mVoxel)) {
                return true;
            }
        }
    }
    return false;
}

/// Those of `water` a walker of `size` can come to at all.
std::vector<WaterSheet> findSheets(
    const VoxelField& field,
    const std::span<const WaterPlane> water,
    const AgentVoxels& size,
    const BuildSettings& settings
) {
    std::vector<WaterSheet> sheets;
    sheets.reserve(water.size());
    for (const WaterPlane& plane : water) {
        const WaterSheet sheet{ .mVoxel = getSwimVoxel(plane, size, settings),
            .mColumns = getColumns(plane.mMin.x(), plane.mMax.x(), field.get().getShape().mAcross, settings),
            .mRows = getColumns(plane.mMin.y(), plane.mMax.y(), field.get().getShape().mRows, settings) };
        if (isInTheOpen(sheet, field)) {
            sheets.push_back(sheet);
        }
    }
    return sheets;
}

/// `field` with the water a walker of `size` swims in, on a field of its own.
Heightfield addWater(
    const VoxelField& field,
    const std::span<const WaterPlane> water,
    const AgentVoxels& size,
    const BuildSettings& settings
) {
    std::optional<std::int32_t> bottom;
    std::optional<std::int32_t> top;
    if (field.holdsGround()) {
        bottom = field.getBottom();
        top = field.getTop();
    }
    const std::vector<WaterSheet> sheets = findSheets(field, water, size, settings);
    for (const WaterSheet& sheet : sheets) {
        bottom = std::min(bottom.value_or(sheet.mVoxel), sheet.mVoxel);
        top = std::max(top.value_or(sheet.mVoxel + 1), sheet.mVoxel + 1);
    }
    FieldShape shape = field.get().getShape();
    shape.mLeast.y() = static_cast<float>(bottom.value_or(0)) * settings.mCellHeight;
    shape.mMost.y() = static_cast<float>(top.value_or(0) + 1) * settings.mCellHeight;
    Heightfield solid(shape);
    if (field.holdsGround()) {
        solid.addSpans(field.get(), field.getBottom() - *bottom);
    }

    const std::int32_t climb = getClimbVoxels(settings);
    for (const WaterSheet& sheet : sheets) {
        const std::int32_t voxel = sheet.mVoxel - *bottom;
        if (voxel >= Heightfield::sHeightMost) {
            continue;
        }
        const SolidSpan span{ .mLower = voxel, .mUpper = voxel + 1, .mArea = AreaType_water };
        for (std::int32_t row = sheet.mRows.mBegin; row < sheet.mRows.mEnd; ++row) {
            for (std::int32_t column = sheet.mColumns.mBegin; column < sheet.mColumns.mEnd; ++column) {
                if (!field.isUnderLand(column, row, sheet.mVoxel)) {
                    solid.addSpan(column, row, span, climb);
                }
            }
        }
    }
    return solid;
}

/// The ground of `field` and `water` that a walker of `size` can stand on.
OpenField openGround(
    const VoxelField& field,
    const std::span<const WaterPlane> water,
    const AgentVoxels& size,
    const BuildSettings& settings
) {
    const std::int32_t climb = getClimbVoxels(settings);
    Heightfield solid = addWater(field, water, size, settings);
    filterLowObstacles(solid, climb);
    filterLedges(solid, size.mHeight, climb);
    filterLowCeilings(solid, size.mHeight);
    OpenField open = openSpans(solid, size.mHeight, climb);
    erode(open, size.mRadius);
    return open;
}
} // namespace

Result<TileMesh, BuildError> buildPolygons(
    const VoxelField& field,
    const std::span<const WaterPlane> water,
    const AgentVoxels& size,
    const BuildSettings& settings
) {
    if (!std::ranges::all_of(water, [&](const WaterPlane& plane) {
            return std::abs(plane.mLevel * settings.mRecastScaleFactor) < sCoordinateMost;
        })) {
        return Err{ BuildError::OutOfRange };
    }

    OpenField open = openGround(field, water, size, settings);
    const RegionSettings regions{ .mBorder = settings.mBorderSize,
        .mGroundLeast = settings.mRegionMinArea,
        .mJoinedMost = settings.mRegionMergeArea };
    if (!cutRegions(open, regions)) {
        return Err{ BuildError::TooManyRegions };
    }

    const ContourSettings outline{ .mErrorMost = settings.mMaxSimplificationError,
        .mEdgeMost
        = static_cast<std::int32_t>(std::round(static_cast<float>(settings.mMaxEdgeLen) / settings.mCellSize)) };
    const std::size_t corners
        = std::min(static_cast<std::size_t>(settings.mMaxVertsPerPoly), TileMesh::sPolygonVertices);
    const std::optional<PolygonMesh> mesh = buildPolygonMesh(traceContours(open, outline), corners);
    if (!mesh.has_value()) {
        return Err{ BuildError::TooManyCorners };
    }
    if (mesh->getPolygonCount() == 0) {
        return TileMesh();
    }
    if (mesh->getPolygonCount() > TileMesh::sPolygonsMost) {
        return Err{ BuildError::TooManyPolygons };
    }

    const DetailSettings heights{ .mSampleDistance
        = settings.mDetailSampleDist < 0.9f ? 0.0f : settings.mCellSize * settings.mDetailSampleDist,
        .mErrorMost = settings.mCellHeight * settings.mDetailSampleMaxError,
        .mEdgeErrorMost = settings.mMaxSimplificationError };
    const HeightDetail detail = addHeightDetail(*mesh, open, heights);
    return TileMesh(
        TileMeshView{ .mMinHeight = open.mShape.mLeast.y(),
            .mMaxHeight = open.mShape.mMost.y(),
            .mDetailMeshes = detail.mMeshes,
            .mDetailVertices = detail.mVertices,
            .mVertices = mesh->mVertices,
            .mPolygons = mesh->mPolygons,
            .mAreas = mesh->mAreas,
            .mDetailTriangles = detail.mTriangles }
    );
}
} // namespace Nav
