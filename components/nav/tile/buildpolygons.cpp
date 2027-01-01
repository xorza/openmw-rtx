#include "buildpolygons.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <span>
#include <utility>
#include <vector>

#include <glm/vec2.hpp>

#include <components/nav/polygons/contours.hpp>
#include <components/nav/polygons/fulllayers.hpp>
#include <components/nav/polygons/heightdetail.hpp>
#include <components/nav/polygons/openfield.hpp>
#include <components/nav/polygons/polygonmesh.hpp>
#include <components/nav/polygons/regions.hpp>
#include <components/nav/polygons/solidfield.hpp>
#include <components/nav/polygons/solidoverlay.hpp>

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
            .mColumns = getColumns(plane.mMin.x, plane.mMax.x, field.get().mShape.mAcross, settings),
            .mRows = getColumns(plane.mMin.y, plane.mMax.y, field.get().mShape.mRows, settings) };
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
    shape.mLeast.y = static_cast<float>(bottom) * settings.mCellHeight;
    shape.mMost.y = static_cast<float>(top + 1) * settings.mCellHeight;
    const SolidField& from = field.get();
    const std::int32_t raised = field.holdsGround() ? field.getBottom() - bottom : 0;
    const std::int32_t climb = getClimbVoxels(settings);
    std::size_t most = from.getCount();
    for (const WaterSheet& sheet : sheets) {
        most += static_cast<std::size_t>(sheet.mColumns.mEnd - sheet.mColumns.mBegin)
            * static_cast<std::size_t>(sheet.mRows.mEnd - sheet.mRows.mBegin);
    }
    if (most > std::numeric_limits<std::uint32_t>::max()) {
        return Err{ BuildError::OutOfRange };
    }
    SolidOverlay out(from, shape, raised, most);
    const WaterSheet& first = sheets.front();
    if (sheets.size() == 1 && first.mColumns.mBegin == 0 && first.mColumns.mEnd == shape.mAcross
        && first.mRows.mBegin == 0 && first.mRows.mEnd == shape.mRows) {
        const std::int32_t voxel = first.mVoxel - bottom;
        const SolidSpan span{ .mLower = voxel, .mUpper = voxel + 1, .mArea = AreaType_water };
        for (std::int32_t row = 0; row < shape.mRows; ++row) {
            for (std::int32_t column = 0; column < shape.mAcross; ++column) {
                if (field.isUnderLand(column, row, first.mVoxel)) {
                    out.appendColumn();
                } else {
                    out.appendColumn(span, climb);
                }
            }
        }
        return std::move(out).finish();
    }
    for (std::int32_t row = 0; row < shape.mRows; ++row) {
        for (std::int32_t column = 0; column < shape.mAcross; ++column) {
            out.appendColumn();
            for (const WaterSheet& sheet : sheets) {
                if (column < sheet.mColumns.mBegin || column >= sheet.mColumns.mEnd || row < sheet.mRows.mBegin
                    || row >= sheet.mRows.mEnd || field.isUnderLand(column, row, sheet.mVoxel)) {
                    continue;
                }
                const std::int32_t voxel = sheet.mVoxel - bottom;
                out.add({ .mLower = voxel, .mUpper = voxel + 1, .mArea = AreaType_water }, climb);
            }
        }
    }
    return std::move(out).finish();
}

template <class Field>
Result<TileMesh, BuildError> makeMesh(const Field& open, const Contours& contours, const BuildSettings& settings) {
    const std::size_t corners
        = std::min(static_cast<std::size_t>(settings.mMaxVertsPerPoly), TileMesh::sPolygonVertices);
    const std::optional<PolygonMesh> mesh = buildPolygonMesh(contours, corners);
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
        TileMeshView{ .mMinHeight = open.mShape.mLeast.y,
            .mMaxHeight = open.mShape.mMost.y,
            .mDetailMeshes = detail.mMeshes,
            .mDetailVertices = detail.mVertices,
            .mVertices = mesh->mVertices,
            .mPolygons = mesh->mPolygons,
            .mAreas = mesh->mAreas,
            .mDetailTriangles = detail.mTriangles }
    );
}

Result<TileMesh, BuildError> buildGround(
    const SolidField& solid,
    const WalkerShape& walker,
    const BuildSettings& settings
) {
    if (const auto layers = FullLayers::find(solid, walker)) {
        return makeMesh(*layers, traceContours(*layers), settings);
    }
    OpenField open = openGround(solid, walker);
    if (!cutRegions(open, { .mGroundLeast = settings.mRegionMinArea })) {
        return Err{ BuildError::TooManyRegions };
    }

    const ContourSettings outline{ .mErrorMost = settings.mMaxSimplificationError,
        .mEdgeMost
        = static_cast<std::int32_t>(std::round(static_cast<float>(settings.mMaxEdgeLen) / settings.mCellSize)) };
    return makeMesh(open, traceContours(open, outline), settings);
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

    const WalkerShape walker{ .mHeight = size.mHeight,
        .mRadius = size.mRadius,
        .mClimb = getClimbVoxels(settings),
        .mBorder = getBorder(size, settings) };
    const std::vector<WaterSheet> sheets = findSheets(field, water, size, settings);
    if (sheets.empty()) {
        return buildGround(field.get(), walker, settings);
    }
    const Result<SolidField, BuildError> flooded = addWater(field, sheets, settings);
    if (!flooded.isOk()) {
        return Err{ flooded.error() };
    }
    return buildGround(flooded.value(), walker, settings);
}
} // namespace Nav
