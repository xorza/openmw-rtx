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
#include <components/nav/polygons/heightdetail.hpp>
#include <components/nav/polygons/openfield.hpp>
#include <components/nav/polygons/polygonmesh.hpp>
#include <components/nav/polygons/regions.hpp>
#include <components/nav/polygons/solidbuilder.hpp>
#include <components/nav/polygons/solidfield.hpp>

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
            .mColumns = getColumns(plane.mMin.x(), plane.mMax.x(), field.get().mShape.mAcross, settings),
            .mRows = getColumns(plane.mMin.y(), plane.mMax.y(), field.get().mShape.mRows, settings) };
        if (isInTheOpen(sheet, field)) {
            sheets.push_back(sheet);
        }
    }
    return sheets;
}

/// `field` with the water of `sheets` on it. An error where the two reach further than is counted.
Result<SolidField, BuildError> addWater(
    const VoxelField& field,
    const std::span<const WaterSheet> sheets,
    const BuildSettings& settings
) {
    std::int32_t bottom = sheets.front().mVoxel;
    std::int32_t top = bottom + 1;
    for (const WaterSheet& sheet : sheets) {
        bottom = std::min(bottom, sheet.mVoxel);
        top = std::max(top, sheet.mVoxel + 1);
    }
    if (field.holdsGround()) {
        bottom = std::min(bottom, field.getBottom());
        top = std::max(top, field.getTop());
    }
    if (top - bottom > SolidField::sHeightMost) {
        return Err{ BuildError::OutOfRange };
    }

    FieldShape shape = field.get().mShape;
    shape.mLeast.y() = static_cast<float>(bottom) * settings.mCellHeight;
    shape.mMost.y() = static_cast<float>(top + 1) * settings.mCellHeight;
    SolidBuilder solid
        = field.holdsGround() ? SolidBuilder(shape, field.get(), field.getBottom() - bottom) : SolidBuilder(shape);
    const std::int32_t climb = getClimbVoxels(settings);
    for (const WaterSheet& sheet : sheets) {
        const std::int32_t voxel = sheet.mVoxel - bottom;
        const SolidSpan span{ .mLower = voxel, .mUpper = voxel + 1, .mArea = AreaType_water };
        for (std::int32_t row = sheet.mRows.mBegin; row < sheet.mRows.mEnd; ++row) {
            for (std::int32_t column = sheet.mColumns.mBegin; column < sheet.mColumns.mEnd; ++column) {
                if (!field.isUnderLand(column, row, sheet.mVoxel)) {
                    solid.add(column, row, span, climb);
                }
            }
        }
    }
    return std::move(solid).finish();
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

    const WalkerShape walker{ .mHeight = size.mHeight, .mClimb = getClimbVoxels(settings) };
    const std::vector<WaterSheet> sheets = findSheets(field, water, size, settings);
    OpenField open;
    if (sheets.empty()) {
        open = openGround(field.get(), walker);
    } else {
        const Result<SolidField, BuildError> flooded = addWater(field, sheets, settings);
        if (!flooded.isOk()) {
            return Err{ flooded.error() };
        }
        open = openGround(flooded.value(), walker);
    }
    erode(open, size.mRadius);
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
