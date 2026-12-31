#pragma once

#include <cstdint>
#include <vector>

#include <glm/vec2.hpp>
#include <osg/Vec2i>

#include <components/nav/types/heightfieldshape.hpp>

namespace Nav {
struct GroundTriangle;
struct ShapePart;
struct TileBounds;

/// The land of one cell.
struct CellLand {
    osg::Vec2i mCell;
    std::int32_t mCellSize = 0;
    HeightfieldShape mHeights;
};

/// Adds the triangles of `part` that reach into `box`, both measured from `corner`.
void collectTriangles(
    const ShapePart& part,
    const TileBounds& box,
    const glm::dvec2& corner,
    std::vector<GroundTriangle>& triangles
);

/// Adds the squares of `land` that reach into `box`, two triangles each, both measured from `corner`. Each square is
/// cut along the diagonal the physics cuts it along (`btHeightfieldTerrainShape::setUseDiamondSubdivision`).
void collectTriangles(
    const CellLand& land,
    const TileBounds& box,
    const glm::dvec2& corner,
    std::vector<GroundTriangle>& triangles
);
} // namespace Nav
