#include "buildpolygons.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <vector>

#include <Recast.h>
#include <osg/Vec2f>

#include "agentvoxels.hpp"
#include "buildsettings.hpp"
#include "recastcontext.hpp"
#include "recastparams.hpp"
#include "tilegeometry.hpp"
#include "voxelfield.hpp"

namespace Nav {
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
            .mColumns = getColumns(plane.mMin.x(), plane.mMax.x(), field.get().width, settings),
            .mRows = getColumns(plane.mMin.y(), plane.mMax.y(), field.get().height, settings) };
        if (isInTheOpen(sheet, field)) {
            sheets.push_back(sheet);
        }
    }
    return sheets;
}

/// How high the voxels of a field with a given bottom are counted to.
std::uint16_t clampToField(const std::int32_t voxel) {
    return static_cast<std::uint16_t>(std::clamp(voxel, 0, RC_SPAN_MAX_HEIGHT));
}

/// `field` with the water a walker of `size` swims in, on a field of its own.
Result<void, BuildError> addGroundAndWater(
    RecastContext& context,
    const VoxelField& field,
    const std::span<const WaterPlane> water,
    const AgentVoxels& size,
    const BuildSettings& settings,
    rcHeightfield& solid
) {
    std::optional<std::int32_t> bottom;
    std::optional<std::int32_t> top;
    const rcHeightfield& ground = field.get();
    if (field.holdsGround()) {
        bottom = field.getBottom();
        top = field.getTop();
    }
    const std::vector<WaterSheet> sheets = findSheets(field, water, size, settings);
    for (const WaterSheet& sheet : sheets) {
        bottom = std::min(bottom.value_or(sheet.mVoxel), sheet.mVoxel);
        top = std::max(top.value_or(sheet.mVoxel + 1), sheet.mVoxel + 1);
    }
    const float least[3]
        = { ground.bmin[0], static_cast<float>(bottom.value_or(0)) * settings.mCellHeight, ground.bmin[2] };
    const float most[3]
        = { ground.bmax[0], static_cast<float>(top.value_or(0) + 1) * settings.mCellHeight, ground.bmax[2] };
    if (!rcCreateHeightfield(
            &context, solid, ground.width, ground.height, least, most, settings.mCellSize, settings.mCellHeight
        )) {
        return Err{ BuildError::OutOfMemory };
    }

    const std::int32_t climb = getClimbVoxels(settings);
    if (field.holdsGround()) {
        const std::int32_t raised = field.getBottom() - *bottom;
        for (std::int32_t row = 0; row < ground.height; ++row) {
            for (std::int32_t column = 0; column < ground.width; ++column) {
                for (const rcSpan* span = ground.spans[row * ground.width + column]; span != nullptr;
                    span = span->next) {
                    const std::uint16_t lower = clampToField(static_cast<std::int32_t>(span->smin) + raised);
                    const std::uint16_t upper = clampToField(static_cast<std::int32_t>(span->smax) + raised);
                    if (lower < upper
                        && !rcAddSpan(
                            &context, solid, column, row, lower, upper, static_cast<std::uint8_t>(span->area), climb
                        )) {
                        return Err{ BuildError::OutOfMemory };
                    }
                }
            }
        }
    }

    for (const WaterSheet& sheet : sheets) {
        const std::int32_t voxel = sheet.mVoxel - *bottom;
        if (voxel >= RC_SPAN_MAX_HEIGHT) {
            continue;
        }
        for (std::int32_t row = sheet.mRows.mBegin; row < sheet.mRows.mEnd; ++row) {
            for (std::int32_t column = sheet.mColumns.mBegin; column < sheet.mColumns.mEnd; ++column) {
                if (!field.isUnderLand(column, row, sheet.mVoxel)
                    && !rcAddSpan(
                        &context, solid, column, row, clampToField(voxel), clampToField(voxel + 1), AreaType_water,
                        climb
                    )) {
                    return Err{ BuildError::OutOfMemory };
                }
            }
        }
    }
    return {};
}

std::size_t toSize(const std::int32_t count) {
    return static_cast<std::size_t>(count);
}

/// Of Recast's types this one alone does not free what it holds.
struct FreeDetail {
    void operator()(rcPolyMeshDetail* detail) const { rcFreePolyMeshDetail(detail); }
};

TileMesh makeTileMesh(const rcPolyMesh& mesh, const rcPolyMeshDetail& detail) {
    const std::size_t corners = toSize(mesh.nvp);
    std::vector<std::uint16_t> polygons(toSize(mesh.npolys) * 2 * TileMesh::sPolygonVertices, TileMesh::sNoVertex);
    for (std::size_t i = 0; i < toSize(mesh.npolys); ++i) {
        const std::uint16_t* const from = mesh.polys + i * 2 * corners;
        const auto to = polygons.begin() + static_cast<std::ptrdiff_t>(i * 2 * TileMesh::sPolygonVertices);
        std::copy_n(from, corners, to);
        std::copy_n(from + corners, corners, to + static_cast<std::ptrdiff_t>(TileMesh::sPolygonVertices));
    }
    return TileMesh(
        TileMeshView{ .mMinHeight = mesh.bmin[1],
            .mMaxHeight = mesh.bmax[1],
            .mDetailMeshes = { detail.meshes, toSize(detail.nmeshes) * 4 },
            .mDetailVertices = { detail.verts, toSize(detail.nverts) * 3 },
            .mVertices = { mesh.verts, toSize(mesh.nverts) * 3 },
            .mPolygons = polygons,
            .mAreas = { mesh.areas, toSize(mesh.npolys) },
            .mDetailTriangles = { detail.tris, toSize(detail.ntris) * 4 } }
    );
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
    RecastContext context(settings.mMaxLogLevel);
    const std::int32_t climb = getClimbVoxels(settings);

    rcHeightfield solid;
    if (const auto added = addGroundAndWater(context, field, water, size, settings, solid); !added.isOk()) {
        return Err{ added.error() };
    }
    rcFilterLowHangingWalkableObstacles(&context, climb, solid);
    rcFilterLedgeSpans(&context, size.mHeight, climb, solid);
    rcFilterWalkableLowHeightSpans(&context, size.mHeight, solid);

    rcCompactHeightfield open;
    rcContourSet contours;
    const auto edgeLength
        = static_cast<std::int32_t>(std::round(static_cast<float>(settings.mMaxEdgeLen) / settings.mCellSize));
    if (!rcBuildCompactHeightfield(&context, size.mHeight, climb, solid, open)
        || !rcErodeWalkableArea(&context, size.mRadius, open) || !rcBuildDistanceField(&context, open)
        || !rcBuildRegions(&context, open, settings.mBorderSize, settings.mRegionMinArea, settings.mRegionMergeArea)
        || !rcBuildContours(&context, open, settings.mMaxSimplificationError, edgeLength, contours)) {
        return Err{ BuildError::RecastFailed };
    }
    if (contours.nconts == 0) {
        return TileMesh();
    }

    rcPolyMesh mesh;
    const std::int32_t corners
        = std::min(settings.mMaxVertsPerPoly, static_cast<std::int32_t>(TileMesh::sPolygonVertices));
    if (!rcBuildPolyMesh(&context, contours, corners, mesh)) {
        return Err{ BuildError::RecastFailed };
    }
    if (mesh.npolys == 0) {
        return TileMesh();
    }
    if (toSize(mesh.npolys) > TileMesh::sPolygonsMost) {
        return Err{ BuildError::TooManyPolygons };
    }

    const std::unique_ptr<rcPolyMeshDetail, FreeDetail> detail(rcAllocPolyMeshDetail());
    if (detail == nullptr) {
        return Err{ BuildError::RecastFailed };
    }
    const float distance = settings.mDetailSampleDist < 0.9f ? 0.0f : settings.mCellSize * settings.mDetailSampleDist;
    const float error = settings.mCellHeight * settings.mDetailSampleMaxError;
    if (!rcBuildPolyMeshDetail(&context, mesh, open, distance, error, *detail)) {
        return Err{ BuildError::RecastFailed };
    }
    return makeTileMesh(mesh, *detail);
}
} // namespace Nav
