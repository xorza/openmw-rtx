#include "tilebuilder.hpp"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <span>
#include <utility>
#include <vector>

#include <glm/vec2.hpp>
#include <glm/vec3.hpp>

#include <components/nav/polygons/contours.hpp>
#include <components/nav/polygons/fulllayers.hpp>
#include <components/nav/polygons/heightdetail.hpp>
#include <components/nav/polygons/openfield.hpp>
#include <components/nav/polygons/polygonmesh.hpp>
#include <components/nav/polygons/rasterize.hpp>
#include <components/nav/polygons/regions.hpp>
#include <components/nav/polygons/solidbuilder.hpp>
#include <components/nav/polygons/solidfield.hpp>
#include <components/nav/polygons/solidoverlay.hpp>

#include "agentvoxels.hpp"
#include "buildsettings.hpp"
#include "recastparams.hpp"
#include "tilegeometry.hpp"
#include "voxelfield.hpp"

namespace Nav {
static_assert(AreaType_null == 0);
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

/// A plane's water as a walker swims in it.
struct WaterSheet {
    /// Which voxel of the world the walker stands on.
    std::int32_t mVoxel;
    Columns mColumns;
    Columns mRows;
};

/// Whether some of `sheet` lies above the land.
bool isInTheOpen(const WaterSheet& sheet, const VoxelField& field) {
    if (field.hasLandEverywhere() && sheet.mVoxel < field.getBottom()) {
        return false;
    }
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
Result<std::vector<WaterSheet>, BuildError> findSheets(
    const VoxelField& field,
    const std::span<const WaterPlane> water,
    const AgentVoxels& size,
    const BuildSettings& settings
) {
    std::vector<WaterSheet> sheets;
    sheets.reserve(water.size());
    for (const WaterPlane& plane : water) {
        const float level = plane.mLevel * settings.mRecastScaleFactor;
        const double voxel = static_cast<double>(std::floor(level / settings.mCellHeight)) - size.mSwimDepth;
        if (!(std::abs(level) < sCoordinateMost) || !fitsWorldVoxel(voxel)) {
            return Err{ BuildError::OutOfRange };
        }
        const WaterSheet sheet{ .mVoxel = static_cast<std::int32_t>(voxel),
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
    if (std::int64_t{ top } - bottom > SolidField::sHeightMost) {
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
        if (out.tryCover(span)) {
            return std::move(out).finish();
        }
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
        .mEdgeErrorMost = settings.mMaxSimplificationError,
        .mClimb = getClimbVoxels(settings) };
    const HeightDetail detail = addHeightDetail(*mesh, open, heights);
    if (detail.mVertices.size() / 3 > std::numeric_limits<std::uint16_t>::max()) {
        return Err{ BuildError::TooManyCorners };
    }
    assert(detail.mOrigin.x == detail.mOrigin.z);
    return TileMesh(
        TileMeshView{ .mMinHeight = open.mShape.mLeast.y,
            .mMaxHeight = open.mShape.mMost.y,
            .mDetailOffset = detail.mOrigin.x,
            .mDetailMeshes = detail.mMeshes,
            .mDetailVertices = detail.mVertices,
            .mVertices = mesh->mVertices,
            .mPolygons = mesh->mPolygons,
            .mAreas = mesh->mAreas,
            .mDetailTriangles = detail.mTriangles }
    );
}
} // namespace

Result<VoxelField, BuildError> TileBuilder::fillVoxels(const TileGeometry& geometry) {
    const float scale = mSettings.mRecastScaleFactor;

    // The polygons' height is the second axis.
    std::vector<glm::vec3> corners;
    corners.reserve(geometry.mVertices.size());
    float lowest = 0.0f;
    float highest = 0.0f;
    for (const glm::vec3& vertex : geometry.mVertices) {
        const glm::vec3 corner(vertex.x * scale, vertex.z * scale, vertex.y * scale);
        if (!(std::abs(corner.x) < sCoordinateMost) || !(std::abs(corner.y) < sCoordinateMost)
            || !(std::abs(corner.z) < sCoordinateMost)) {
            return Err{ BuildError::OutOfRange };
        }
        lowest = corners.empty() ? corner.y : std::min(lowest, corner.y);
        highest = corners.empty() ? corner.y : std::max(highest, corner.y);
        corners.push_back(corner);
    }

    // On a whole voxel of the world, so that ground is cut the same whatever lies under it.
    const double first = std::floor(lowest / mSettings.mCellHeight);
    const double last = std::ceil(highest / mSettings.mCellHeight);
    if (!fitsWorldVoxel(first) || !fitsWorldVoxel(last) || last - first >= SolidField::sHeightMost) {
        return Err{ BuildError::OutOfRange };
    }
    const auto bottom = static_cast<std::int32_t>(first);
    const std::int32_t top = static_cast<std::int32_t>(last) + 1;
    const float border = static_cast<float>(mSettings.mBorderSize) * mSettings.mCellSize;
    const float side = static_cast<float>(mSettings.mTileSize) * mSettings.mCellSize;
    const std::int32_t across = mSettings.mTileSize + 2 * mSettings.mBorderSize;
    mSolid.reset(
        FieldShape{ .mAcross = across,
            .mRows = across,
            .mBorder = mSettings.mBorderSize,
            .mLeast = glm::vec3(-border, static_cast<float>(bottom) * mSettings.mCellHeight, -border),
            .mMost = glm::vec3(side + border, static_cast<float>(top + 1) * mSettings.mCellHeight, side + border),
            .mCellSide = mSettings.mCellSize,
            .mCellHeight = mSettings.mCellHeight }
    );
    if (geometry.mIndices.empty()) {
        return VoxelField(mSolid.build(), {}, bottom, top);
    }

    std::vector<std::uint8_t> areas(geometry.mAreas.begin(), geometry.mAreas.end());
    const std::span<const std::int32_t> indices = geometry.mIndices;
    clearSteep(corners, indices, mSettings.mMaxSlope, areas);
    const TriangleView triangles{ .mCorners = corners, .mIndices = indices, .mAreas = areas };
    const std::int32_t climb = getClimbVoxels(mSettings);

    // Only land seals the ground beneath it. A room can lie under an object's floor.
    const std::size_t land = geometry.mLandTriangles;
    assert(land <= areas.size());
    SolidBuilder::Floors landFloors;
    if (land != 0) {
        rasterize(triangles.getFirst(land), climb, mSolid);
        landFloors = mSolid.getFloors();
    }
    rasterize(triangles.getAfter(land), climb, mSolid);
    return VoxelField(mSolid.build(), std::move(landFloors), bottom, top);
}

Result<TileMesh, BuildError> TileBuilder::buildGround(const SolidField& solid, const WalkerShape& walker) {
    if (const auto layers = FullLayers::find(solid, walker)) {
        return makeMesh(*layers, traceContours(*layers), mSettings);
    }
    openGround(solid, walker, mOpen);
    if (!cutRegions(mOpen, { .mGroundLeast = mSettings.mRegionMinArea })) {
        return Err{ BuildError::TooManyRegions };
    }

    const ContourSettings outline{ .mErrorMost = mSettings.mMaxSimplificationError,
        .mEdgeMost
        = static_cast<std::int32_t>(std::round(static_cast<float>(mSettings.mMaxEdgeLen) / mSettings.mCellSize)) };
    return makeMesh(mOpen, traceContours(mOpen, outline), mSettings);
}

Result<TileMesh, BuildError> TileBuilder::buildPolygons(
    const VoxelField& field,
    const std::span<const WaterPlane> water,
    const AgentVoxels& size
) {
    const auto sheets = findSheets(field, water, size, mSettings);
    if (!sheets.isOk()) {
        return Err{ sheets.error() };
    }

    const WalkerShape walker{ .mHeight = size.mHeight,
        .mRadius = size.mRadius,
        .mClimb = getClimbVoxels(mSettings),
        .mBorder = getBorder(size, mSettings) };
    if (sheets.value().empty()) {
        return buildGround(field.get(), walker);
    }
    const Result<SolidField, BuildError> flooded = addWater(field, sheets.value(), mSettings);
    if (!flooded.isOk()) {
        return Err{ flooded.error() };
    }
    return buildGround(flooded.value(), walker);
}
} // namespace Nav
