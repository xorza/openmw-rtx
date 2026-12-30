#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

#include <osg/Vec2f>
#include <osg/Vec3f>

#include <components/nav/types/areatype.hpp>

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
    std::vector<float> mVertices;
    std::vector<std::int32_t> mIndices;
    std::vector<AreaType> mAreas;
    std::vector<WaterPlane> mWater;

    /// Whether an object in it was moved after it was added: ground of one moment, whose tile is never stored.
    bool mHoldsMoved = false;

    bool isEmpty() const { return mIndices.empty() && mWater.empty(); }

    std::size_t getSize() const;
};

/// The geometry of `triangles` and `water`, the same to the bit in whatever order they came. A triangle with a corner
/// that is no number is left out.
TileGeometry makeTileGeometry(
    std::vector<GroundTriangle>&& triangles,
    std::vector<WaterPlane>&& water,
    bool holdsMoved
);
} // namespace Nav
