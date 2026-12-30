#pragma once

#include <cstdint>
#include <vector>

#include <osg/Vec2i>

#include <components/nav/types/heightfieldshape.hpp>

class btVector3;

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

/// Adds the triangles of `part` that reach into `bounds`, measured from `corner`.
void collectTriangles(
    const ShapePart& part,
    const TileBounds& bounds,
    const btVector3& corner,
    std::vector<GroundTriangle>& triangles
);

/// Adds the squares of `land` that reach into `bounds`, two triangles each, measured from `corner`. Each square is cut
/// along the diagonal the physics cuts it along (`btHeightfieldTerrainShape::setUseDiamondSubdivision`).
void collectTriangles(
    const CellLand& land,
    const TileBounds& bounds,
    const btVector3& corner,
    std::vector<GroundTriangle>& triangles
);
} // namespace Nav
