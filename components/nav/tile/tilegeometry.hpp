#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

#include <osg/Vec2f>
#include <osg/Vec3f>

#include <components/nav/types/areatype.hpp>
#include <components/nav/types/link.hpp>

namespace Nav {
struct GroundTriangle {
    AreaType mArea = AreaType_null;
    std::array<osg::Vec3f, 3> mVertices;
};

/// Water over a rectangle of the tile.
struct WaterPlane {
    osg::Vec2f mMin;
    osg::Vec2f mMax;
    float mLevel = 0.0f;
};

/// What stands in one tile and its border, in the game's units from the tile's own corner: equal ground makes equal
/// tiles wherever it lies. Heights are the world's.
struct TileGeometry {
    /// Each once, in order.
    std::vector<osg::Vec3f> mVertices;
    std::vector<std::int32_t> mIndices;
    std::vector<AreaType> mAreas;
    std::vector<WaterPlane> mWater;

    /// Those that start in the tile, where the world has them: the polygons do not depend on them.
    std::vector<Link> mLinks;

    /// Whether an object in it was moved after it was added: ground of one moment, whose tile is never stored.
    bool mHoldsMoved = false;

    bool isEmpty() const { return mIndices.empty() && mWater.empty(); }

    /// Empties it and keeps its memory.
    void clear();
};

/// Makes `triangles` the ground of `geometry`, and orders them and its water, so both are the same to the bit in
/// whatever order they came. A triangle with a corner that is no number is left out.
void setGround(TileGeometry& geometry, std::vector<GroundTriangle>& triangles);
} // namespace Nav
