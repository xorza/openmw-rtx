#include "collecttriangles.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <utility>
#include <variant>

#include <BulletCollision/CollisionShapes/btBvhTriangleMeshShape.h>
#include <LinearMath/btAabbUtil2.h>
#include <LinearMath/btTransform.h>
#include <LinearMath/btVector3.h>

#include <components/bullethelpers/processtrianglecallback.hpp>
#include <components/bullethelpers/transformboundingbox.hpp>
#include <components/misc/convert.hpp>
#include <components/nav/tile/tilebounds.hpp>
#include <components/nav/tile/tilegeometry.hpp>

#include "shapeparts.hpp"

namespace Nav {
namespace {
void addTriangle(
    const btVector3& first,
    const btVector3& second,
    const btVector3& third,
    const AreaType area,
    std::vector<GroundTriangle>& triangles
) {
    triangles.push_back(
        { .mArea = area,
            .mVertices = { Misc::Convert::makeOsgVec3f(first), Misc::Convert::makeOsgVec3f(second),
                Misc::Convert::makeOsgVec3f(third) } }
    );
}

/// The box a mesh is asked for by, before its scale: one a scale of nought made flat may lie anywhere.
std::pair<btVector3, btVector3> removeScale(const btVector3& lowest, const btVector3& highest, const btVector3& scale) {
    std::pair<btVector3, btVector3> box;
    for (std::int32_t axis = 0; axis < 3; ++axis) {
        const btScalar one = scale[axis] == 0 ? -BT_LARGE_FLOAT : lowest[axis] / scale[axis];
        const btScalar other = scale[axis] == 0 ? BT_LARGE_FLOAT : highest[axis] / scale[axis];
        box.first[axis] = std::min(one, other);
        box.second[axis] = std::max(one, other);
    }
    return box;
}

void collectPlane(const float height, const TileBounds& bounds, std::vector<GroundTriangle>& triangles) {
    const osg::Vec3f low(bounds.mMin.x(), bounds.mMin.y(), height);
    const osg::Vec3f high(bounds.mMax.x(), bounds.mMax.y(), height);
    const osg::Vec3f left(bounds.mMin.x(), bounds.mMax.y(), height);
    const osg::Vec3f right(bounds.mMax.x(), bounds.mMin.y(), height);
    triangles.push_back({ .mArea = AreaType_ground, .mVertices = { low, left, high } });
    triangles.push_back({ .mArea = AreaType_ground, .mVertices = { low, high, right } });
}

void collectSurface(
    const CellLand& land,
    const HeightfieldSurface& surface,
    const TileBounds& box,
    const osg::Vec2d& corner,
    std::vector<GroundTriangle>& triangles
) {
    const auto squares = static_cast<std::int32_t>(surface.mSize) - 1;
    const double step = static_cast<double>(land.mCellSize) / squares;
    // The land's own corner, from the tile's.
    const double lowX = static_cast<double>(land.mCell.x()) * land.mCellSize - corner.x();
    const double lowY = static_cast<double>(land.mCell.y()) * land.mCellSize - corner.y();
    const auto begin = [&](const double from) {
        return static_cast<std::int32_t>(std::clamp<double>(std::floor(from / step), 0, squares));
    };
    const auto end = [&](const double to) {
        return static_cast<std::int32_t>(std::clamp<double>(std::ceil(to / step), 0, squares));
    };
    const auto at = [&](const std::int32_t x, const std::int32_t y) {
        return osg::Vec3f(
            static_cast<float>(lowX + x * step), static_cast<float>(lowY + y * step),
            surface.mHeights[static_cast<std::size_t>(y) * surface.mSize + static_cast<std::size_t>(x)]
        );
    };

    const std::int32_t endX = end(box.mMax.x() - lowX);
    const std::int32_t endY = end(box.mMax.y() - lowY);
    for (std::int32_t y = begin(box.mMin.y() - lowY); y < endY; ++y) {
        for (std::int32_t x = begin(box.mMin.x() - lowX); x < endX; ++x) {
            const osg::Vec3f low = at(x, y);
            const osg::Vec3f high = at(x + 1, y + 1);
            const osg::Vec3f left = at(x, y + 1);
            const osg::Vec3f right = at(x + 1, y);
            const bool isEven = (x + y) % 2 == 0;
            triangles.push_back({ .mArea = AreaType_ground, .mVertices = { low, left, isEven ? high : right } });
            triangles.push_back({ .mArea = AreaType_ground, .mVertices = { isEven ? low : left, high, right } });
        }
    }
}
} // namespace

void collectTriangles(
    const ShapePart& part,
    const TileBounds& box,
    const osg::Vec2d& corner,
    std::vector<GroundTriangle>& triangles
) {
    // Past the part's own heights, as a flat floor's lie on its box's side.
    const btVector3 lowest(box.mMin.x(), box.mMin.y(), part.mLowest.z() - 1);
    const btVector3 highest(box.mMax.x(), box.mMax.y(), part.mHighest.z() + 1);
    const btVector3 shift(corner.x(), corner.y(), 0);
    if (!TestAabbAgainstAabb2(lowest, highest, part.mLowest - shift, part.mHighest - shift)) {
        return;
    }
    const btTransform transform(part.mTransform.getBasis(), part.mTransform.getOrigin() - shift);

    if (part.mMesh == nullptr) {
        // Two triangles a side, of the corners by number: a bit an axis, set for its lower end.
        constexpr std::array<std::array<std::uint32_t, 3>, 12> sides{ { { 0, 2, 3 }, { 3, 1, 0 }, { 0, 4, 6 },
            { 6, 2, 0 }, { 0, 1, 5 }, { 5, 4, 0 }, { 7, 5, 1 }, { 1, 3, 7 }, { 7, 3, 2 }, { 2, 6, 7 }, { 7, 6, 4 },
            { 4, 5, 7 } } };
        std::array<btVector3, 8> ends;
        for (std::uint32_t i = 0; i < ends.size(); ++i) {
            const btVector3 signs((i & 1) == 0 ? 1 : -1, (i & 2) == 0 ? 1 : -1, (i & 4) == 0 ? 1 : -1);
            ends[i] = transform(part.mScale * signs);
        }
        for (const std::array<std::uint32_t, 3>& side : sides) {
            addTriangle(ends[side[0]], ends[side[1]], ends[side[2]], part.mArea, triangles);
        }
        return;
    }

    btVector3 localLowest = lowest;
    btVector3 localHighest = highest;
    BulletHelpers::transformBoundingBox(transform.inverse(), localLowest, localHighest);
    const auto [askedLowest, askedHighest] = removeScale(localLowest, localHighest, part.mScale);
    auto callback
        = BulletHelpers::makeProcessTriangleCallback([&](const btVector3* vertices, std::int32_t, std::int32_t) {
              const std::array<btVector3, 3> placed{ transform(vertices[0] * part.mScale),
                  transform(vertices[1] * part.mScale), transform(vertices[2] * part.mScale) };
              // The mesh answers with all that is near the box in its own axes, which is a wider one than the tile's.
              if (TestTriangleAgainstAabb2(placed.data(), lowest, highest)) {
                  // The other way round, which is up as the voxels take it.
                  addTriangle(placed[2], placed[1], placed[0], part.mArea, triangles);
              }
          });
    part.mMesh->processAllTriangles(&callback, askedLowest, askedHighest);
}

void collectTriangles(
    const CellLand& land,
    const TileBounds& box,
    const osg::Vec2d& corner,
    std::vector<GroundTriangle>& triangles
) {
    if (const auto* const surface = std::get_if<HeightfieldSurface>(&land.mHeights)) {
        collectSurface(land, *surface, box, corner, triangles);
    } else if (const std::optional<TileBounds> met
        = getIntersection(box, makeCellBounds(land.mCell, land.mCellSize, corner))) {
        collectPlane(std::get<HeightfieldPlane>(land.mHeights).mHeight, *met, triangles);
    }
}
} // namespace Nav
