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

void collectPlane(
    const float height,
    const TileBounds& bounds,
    const btVector3& corner,
    std::vector<GroundTriangle>& triangles
) {
    const auto at = [&](const float x, const float y) {
        return osg::Vec3f(static_cast<float>(x - corner.x()), static_cast<float>(y - corner.y()), height);
    };
    const osg::Vec3f low = at(bounds.mMin.x(), bounds.mMin.y());
    const osg::Vec3f high = at(bounds.mMax.x(), bounds.mMax.y());
    const osg::Vec3f left = at(bounds.mMin.x(), bounds.mMax.y());
    const osg::Vec3f right = at(bounds.mMax.x(), bounds.mMin.y());
    triangles.push_back({ .mArea = AreaType_ground, .mVertices = { low, left, high } });
    triangles.push_back({ .mArea = AreaType_ground, .mVertices = { low, high, right } });
}

void collectSurface(
    const CellLand& land,
    const HeightfieldSurface& surface,
    const TileBounds& bounds,
    const btVector3& corner,
    std::vector<GroundTriangle>& triangles
) {
    const auto squares = static_cast<std::int32_t>(surface.mSize) - 1;
    const double step = static_cast<double>(land.mCellSize) / squares;
    const double lowX = static_cast<double>(land.mCell.x()) * land.mCellSize;
    const double lowY = static_cast<double>(land.mCell.y()) * land.mCellSize;
    const auto begin = [&](const double from) {
        return static_cast<std::int32_t>(std::clamp<double>(std::floor(from / step), 0, squares));
    };
    const auto end = [&](const double to) {
        return static_cast<std::int32_t>(std::clamp<double>(std::ceil(to / step), 0, squares));
    };
    const auto at = [&](const std::int32_t x, const std::int32_t y) {
        return osg::Vec3f(
            static_cast<float>(lowX + x * step - corner.x()), static_cast<float>(lowY + y * step - corner.y()),
            surface.mHeights[static_cast<std::size_t>(y) * surface.mSize + static_cast<std::size_t>(x)]
        );
    };

    const std::int32_t endX = end(bounds.mMax.x() - lowX);
    const std::int32_t endY = end(bounds.mMax.y() - lowY);
    for (std::int32_t y = begin(bounds.mMin.y() - lowY); y < endY; ++y) {
        for (std::int32_t x = begin(bounds.mMin.x() - lowX); x < endX; ++x) {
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
    const TileBounds& bounds,
    const btVector3& corner,
    std::vector<GroundTriangle>& triangles
) {
    // Past the part's own heights, as a flat floor's lie on its box's side.
    const btVector3 lowest(bounds.mMin.x(), bounds.mMin.y(), part.mLowest.z() - 1);
    const btVector3 highest(bounds.mMax.x(), bounds.mMax.y(), part.mHighest.z() + 1);
    if (!TestAabbAgainstAabb2(lowest, highest, part.mLowest, part.mHighest)) {
        return;
    }

    if (part.mMesh == nullptr) {
        // Two triangles a side, of the corners by number: a bit an axis, set for its lower end.
        constexpr std::array<std::array<std::uint32_t, 3>, 12> sides{ { { 0, 2, 3 }, { 3, 1, 0 }, { 0, 4, 6 },
            { 6, 2, 0 }, { 0, 1, 5 }, { 5, 4, 0 }, { 7, 5, 1 }, { 1, 3, 7 }, { 7, 3, 2 }, { 2, 6, 7 }, { 7, 6, 4 },
            { 4, 5, 7 } } };
        std::array<btVector3, 8> box;
        for (std::uint32_t i = 0; i < box.size(); ++i) {
            const btVector3 signs((i & 1) == 0 ? 1 : -1, (i & 2) == 0 ? 1 : -1, (i & 4) == 0 ? 1 : -1);
            box[i] = part.mTransform(part.mScale * signs) - corner;
        }
        for (const std::array<std::uint32_t, 3>& side : sides) {
            addTriangle(box[side[0]], box[side[1]], box[side[2]], part.mArea, triangles);
        }
        return;
    }

    btVector3 localLowest = lowest;
    btVector3 localHighest = highest;
    BulletHelpers::transformBoundingBox(part.mTransform.inverse(), localLowest, localHighest);
    const auto [askedLowest, askedHighest] = removeScale(localLowest, localHighest, part.mScale);
    auto callback
        = BulletHelpers::makeProcessTriangleCallback([&](const btVector3* vertices, std::int32_t, std::int32_t) {
              const std::array<btVector3, 3> placed{ part.mTransform(vertices[0] * part.mScale),
                  part.mTransform(vertices[1] * part.mScale), part.mTransform(vertices[2] * part.mScale) };
              // The mesh answers with all that is near the box in its own axes, which is a wider one than the tile's.
              if (TestTriangleAgainstAabb2(placed.data(), lowest, highest)) {
                  // The other way round, which is up as the voxels take it.
                  addTriangle(placed[2] - corner, placed[1] - corner, placed[0] - corner, part.mArea, triangles);
              }
          });
    part.mMesh->processAllTriangles(&callback, askedLowest, askedHighest);
}

void collectTriangles(
    const CellLand& land,
    const TileBounds& bounds,
    const btVector3& corner,
    std::vector<GroundTriangle>& triangles
) {
    if (const auto* const surface = std::get_if<HeightfieldSurface>(&land.mHeights)) {
        collectSurface(land, *surface, bounds, corner, triangles);
    } else if (const std::optional<TileBounds> met
        = getIntersection(bounds, maxCellTileBounds(land.mCell, land.mCellSize))) {
        collectPlane(std::get<HeightfieldPlane>(land.mHeights).mHeight, *met, corner, triangles);
    }
}
} // namespace Nav
