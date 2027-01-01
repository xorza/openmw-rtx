#pragma once

#include <algorithm>
#include <array>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <utility>
#include <vector>

#include <glm/vec2.hpp>
#include <glm/vec3.hpp>

#include <components/nav/tile/agentvoxels.hpp>
#include <components/nav/tile/buildsettings.hpp>
#include <components/nav/tile/groundbuilder.hpp>
#include <components/nav/tile/tilebuilder.hpp>
#include <components/nav/tile/tilegeometry.hpp>
#include <components/nav/tile/tilemesh.hpp>
#include <components/nav/tile/voxelfield.hpp>
#include <components/nav/types/areatype.hpp>
#include <components/nav/types/voxelcorner.hpp>

namespace Nav::Tests {
/// The game's own, where a voxel is `sVoxel` units and a step of 5 is climbed.
inline BuildSettings makeGameSettings() {
    BuildSettings settings;
    settings.mCellHeight = 0.2f;
    settings.mCellSize = 0.2f;
    settings.mDetailSampleDist = 6.0f;
    settings.mDetailSampleMaxError = 1.0f;
    settings.mMaxClimb = 34.0f;
    settings.mMaxSimplificationError = 1.3f;
    settings.mMaxSlope = 46.0f;
    settings.mRecastScaleFactor = 0.029411764705882353f;
    settings.mSwimHeightScale = 0.9f;
    settings.mBorderSize = 16;
    settings.mMaxEdgeLen = 12;
    settings.mMaxPolygons = 4096;
    settings.mMaxVertsPerPoly = 6;
    settings.mRegionMinArea = 64;
    settings.mTileSize = 128;
    return settings;
}

inline constexpr float sVoxel = 6.8f;

inline constexpr AgentVoxels sPerson{ .mRadius = 7, .mHeight = 20, .mSwimDepth = 18 };

/// The columns and rows `[mBegin, mEnd)` of a world of voxels, whose tile `n` is columns `128 n` to `128 (n + 1)`.
struct Rows {
    std::int32_t mBegin;
    std::int32_t mEnd;
};

/// Ground told in whole voxels. Each face stands a quarter of a voxel inside those it fills, so no rounding moves it.
class VoxelScene {
public:
    /// A sheet to walk on, whose top is the voxel edge `height`.
    void addFloor(const Rows x, const Rows y, const std::int32_t height, const AreaType area = AreaType_ground) {
        addSheet(x, y, getSlope(x, height, 0), area, mObjects);
    }

    /// A sheet that rises `rise` voxels a column from `height` at the first.
    void addSlope(const Rows x, const Rows y, const std::int32_t height, const float rise) {
        addSheet(x, y, getSlope(x, height, rise), AreaType_ground, mObjects);
    }

    /// The game's land, which is solid down from here: a sheet that rises `rise` voxels a column from `height`.
    void addLand(const Rows x, const Rows y, const std::int32_t height, const float rise = 0) {
        addSheet(x, y, getSlope(x, height, rise), AreaType_ground, mLand);
    }

    /// Filled from the voxel edge `z.mBegin` to `z.mEnd`, with no floor on top.
    void addWall(const Rows x, const Rows y, const Rows z) {
        for (std::int32_t column = x.mBegin; column < x.mEnd; ++column) {
            const float at = static_cast<float>(column) + 0.5f;
            const std::array corners{ glm::vec3(at, first(y), first(z)), glm::vec3(at, last(y), first(z)),
                glm::vec3(at, last(y), last(z)), glm::vec3(at, first(y), last(z)) };
            addQuad(corners, AreaType_ground, mObjects);
        }
    }

    /// Water over the whole world, its level the voxel edge `level`.
    void addWater(const std::int32_t level) { mLevels.push_back(static_cast<float>(level) + 0.25f); }

    /// What of it tile `tile` of the first row is made from, triangles in the order they were added or the other way.
    TileGeometry gather(const std::int32_t tile, const bool backwards = false) const {
        const glm::vec3 corner(static_cast<float>(128 * tile), 0.0f, 0.0f);
        std::vector<GroundTriangle> land = mLand;
        std::vector<GroundTriangle> objects = mObjects;
        for (std::vector<GroundTriangle>* const triangles : { &land, &objects }) {
            for (GroundTriangle& triangle : *triangles) {
                for (glm::vec3& vertex : triangle.mVertices) {
                    vertex = (vertex - corner) * sVoxel;
                }
            }
        }
        std::vector<WaterPlane> water;
        water.reserve(mLevels.size());
        for (const float level : mLevels) {
            water.push_back(
                { .mMin = glm::vec2(-1e6f, -1e6f), .mMax = glm::vec2(1e6f, 1e6f), .mLevel = level * sVoxel }
            );
        }
        if (backwards) {
            std::ranges::reverse(land);
            std::ranges::reverse(objects);
            std::ranges::reverse(water);
        }
        TileGeometry geometry;
        geometry.mWater = std::move(water);
        GroundBuilder{}.setGround(geometry, land, objects);
        return geometry;
    }

private:
    std::vector<GroundTriangle> mLand;
    std::vector<GroundTriangle> mObjects;
    std::vector<float> mLevels;

    static float first(const Rows rows) { return static_cast<float>(rows.mBegin) + 0.25f; }

    static float last(const Rows rows) { return static_cast<float>(rows.mEnd) - 0.25f; }

    /// How high a sheet's first and last edge across `x` lie.
    struct Slope {
        float mLow;
        float mHigh;
    };

    static Slope getSlope(const Rows x, const std::int32_t height, const float rise) {
        const float from = static_cast<float>(height) - 0.25f;
        const auto begin = static_cast<float>(x.mBegin);
        return { .mLow = from + (first(x) - begin) * rise, .mHigh = from + (last(x) - begin) * rise };
    }

    static void addSheet(
        const Rows x,
        const Rows y,
        const Slope& slope,
        const AreaType area,
        std::vector<GroundTriangle>& triangles
    ) {
        const float low = slope.mLow;
        const float high = slope.mHigh;
        const std::array corners{ glm::vec3(first(x), first(y), low), glm::vec3(last(x), first(y), high),
            glm::vec3(last(x), last(y), high), glm::vec3(first(x), last(y), low) };
        addQuad(corners, area, triangles);
    }

    static void addQuad(
        const std::array<glm::vec3, 4>& corners,
        const AreaType area,
        std::vector<GroundTriangle>& triangles
    ) {
        // Counter-clockwise from above is the field's way up once the axes are swapped, as the game's triangles stand.
        triangles.push_back({ .mArea = area, .mVertices = { corners[0], corners[2], corners[1] } });
        triangles.push_back({ .mArea = area, .mVertices = { corners[0], corners[3], corners[2] } });
    }
};

/// Which squares of a tile a polygon covers the middle of, a layer above another counted apart.
class Squares {
public:
    explicit Squares(const TileMesh& mesh)
        : mAreas(static_cast<std::size_t>(sSide) * sSide) {
        const TileMeshView view = mesh.view();
        constexpr std::size_t size = 2 * TileMesh::sPolygonVertices;
        for (std::size_t i = 0; i < view.mAreas.size(); ++i) {
            addPolygon(view, view.mPolygons.subspan(i * size, TileMesh::sPolygonVertices), view.mAreas[i]);
        }
    }

    const std::vector<std::uint8_t>& at(const std::int32_t x, const std::int32_t y) const {
        return mAreas[static_cast<std::size_t>(y) * sSide + static_cast<std::size_t>(x)];
    }

    /// How many of `x` and `y` are open.
    std::int32_t count(const Rows x, const Rows y) const {
        std::int32_t open = 0;
        for (std::int32_t row = y.mBegin; row < y.mEnd; ++row) {
            for (std::int32_t column = x.mBegin; column < x.mEnd; ++column) {
                open += at(column, row).empty() ? 0 : 1;
            }
        }
        return open;
    }

    std::int32_t count() const { return count({ 0, sSide }, { 0, sSide }); }

private:
    static constexpr std::int32_t sSide = 128;

    std::vector<std::vector<std::uint8_t>> mAreas;

    void addPolygon(const TileMeshView& view, const std::span<const std::uint16_t> polygon, const std::uint8_t area) {
        for (std::int32_t y = 0; y < sSide; ++y) {
            for (std::int32_t x = 0; x < sSide; ++x) {
                if (holds(view, polygon, static_cast<float>(x) + 0.5f, static_cast<float>(y) + 0.5f)) {
                    mAreas[static_cast<std::size_t>(y) * sSide + static_cast<std::size_t>(x)].push_back(area);
                }
            }
        }
    }

    static bool holds(
        const TileMeshView& view,
        const std::span<const std::uint16_t> polygon,
        const float x,
        const float y
    ) {
        bool inside = false;
        std::size_t corners = 0;
        while (corners < polygon.size() && polygon[corners] != TileMesh::sNoVertex) {
            ++corners;
        }
        for (std::size_t i = 0, j = corners - 1; i < corners; j = i++) {
            const VoxelCorner& a = view.mVertices[polygon[i]];
            const VoxelCorner& b = view.mVertices[polygon[j]];
            const auto ay = static_cast<float>(a.mRow);
            const auto by = static_cast<float>(b.mRow);
            if ((ay > y) != (by > y)
                && x < static_cast<float>(b.mColumn - a.mColumn) * (y - ay) / (by - ay)
                        + static_cast<float>(a.mColumn)) {
                inside = !inside;
            }
        }
        return inside;
    }
};

inline TileMesh build(const TileGeometry& geometry, const AgentVoxels& size, const BuildSettings& settings) {
    TileBuilder builder(settings);
    const auto field = builder.fillVoxels(geometry);
    assert(field.isOk());
    auto mesh = builder.buildPolygons(field.value(), geometry.mWater, size);
    assert(mesh.isOk());
    return std::move(mesh.value());
}

inline TileMesh build(const VoxelScene& scene, const std::int32_t tile = 0, const AgentVoxels& size = sPerson) {
    return build(scene.gather(tile), size, makeGameSettings());
}

/// A number for each polygon, the same for those a walk inside the tile joins.
inline std::vector<std::size_t> groupPolygons(const TileMesh& mesh) {
    const TileMeshView view = mesh.view();
    constexpr std::size_t size = 2 * TileMesh::sPolygonVertices;
    std::vector<std::size_t> groups(view.mAreas.size());
    for (std::size_t i = 0; i < groups.size(); ++i) {
        groups[i] = i;
    }
    for (bool changed = true; changed;) {
        changed = false;
        for (std::size_t i = 0; i < groups.size(); ++i) {
            for (std::size_t j = 0; j < TileMesh::sPolygonVertices; ++j) {
                const std::uint16_t past = view.mPolygons[i * size + TileMesh::sPolygonVertices + j];
                if (past < groups.size() && groups[past] < groups[i]) {
                    groups[i] = groups[past];
                    changed = true;
                }
            }
        }
    }
    return groups;
}

/// How many parts of a tile no walk inside it joins.
inline std::size_t countParts(const TileMesh& mesh) {
    std::size_t parts = 0;
    const std::vector<std::size_t> groups = groupPolygons(mesh);
    for (std::size_t i = 0; i < groups.size(); ++i) {
        parts += groups[i] == i ? 1 : 0;
    }
    return parts;
}
} // namespace Nav::Tests
