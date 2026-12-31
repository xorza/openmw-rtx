#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

#include <glm/vec2.hpp>
#include <glm/vec3.hpp>

#include <components/nav/types/areatype.hpp>
#include <components/nav/types/link.hpp>

namespace Nav {
struct GroundTriangle {
    AreaType mArea = AreaType_null;
    std::array<glm::vec3, 3> mVertices;
};

/// Water over a rectangle of the tile.
struct WaterPlane {
    glm::vec2 mMin;
    glm::vec2 mMax;
    float mLevel = 0.0f;
};

/// What stands in one tile and its border, in the game's units from the tile's own corner: equal ground makes equal
/// tiles wherever it lies. Heights are the world's.
struct TileGeometry {
    /// Each once, in order.
    std::vector<glm::vec3> mVertices;
    std::vector<std::int32_t> mIndices;
    std::vector<AreaType> mAreas;

    /// How many of the triangles, the first ones, are the land's: it has no holes, so what lies under it is solid.
    std::uint32_t mLandTriangles = 0;

    std::vector<WaterPlane> mWater;

    /// Those that start in the tile, where the world has them: the polygons do not depend on them.
    std::vector<Link> mLinks;

    /// Whether an object in it was moved after it was added: ground of one moment, whose tile is never stored.
    bool mHoldsMoved = false;

    bool isEmpty() const { return mIndices.empty() && mWater.empty(); }

    /// Empties it and keeps its memory.
    void clear();
};

/// Makes `land` and `objects` the ground of `geometry`, and orders each and the water, so all are the same to the bit
/// in whatever order they came. A triangle with a corner that is no number is left out.
void setGround(TileGeometry& geometry, std::vector<GroundTriangle>& land, std::vector<GroundTriangle>& objects);
} // namespace Nav
