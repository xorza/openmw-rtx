#include "tilegeometry.hpp"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <tuple>
#include <utility>
#include <vector>

namespace Nav {
namespace {
bool isNumber(const GroundTriangle& triangle) {
    return std::ranges::all_of(triangle.mVertices, [](const osg::Vec3f& vertex) {
        return !std::isnan(vertex.x()) && !std::isnan(vertex.y()) && !std::isnan(vertex.z());
    });
}

/// With one nought, where -0 equals 0 and is other bytes.
osg::Vec3f withOneNought(const osg::Vec3f& vertex) {
    return osg::Vec3f(vertex.x() + 0.0f, vertex.y() + 0.0f, vertex.z() + 0.0f);
}
} // namespace

std::size_t TileGeometry::getSize() const {
    return mVertices.size() * sizeof(float) + mIndices.size() * sizeof(std::int32_t) + mAreas.size() * sizeof(AreaType)
        + mWater.size() * sizeof(WaterPlane);
}

TileGeometry makeTileGeometry(
    std::vector<GroundTriangle>&& triangles,
    std::vector<WaterPlane>&& water,
    const bool holdsMoved
) {
    std::erase_if(triangles, [](const GroundTriangle& triangle) { return !isNumber(triangle); });

    std::vector<osg::Vec3f> vertices;
    vertices.reserve(3 * triangles.size());
    for (GroundTriangle& triangle : triangles) {
        for (osg::Vec3f& vertex : triangle.mVertices) {
            vertex = withOneNought(vertex);
            vertices.push_back(vertex);
        }
    }
    std::ranges::sort(triangles, [](const GroundTriangle& lhs, const GroundTriangle& rhs) {
        return std::tie(lhs.mArea, lhs.mVertices) < std::tie(rhs.mArea, rhs.mVertices);
    });
    // The vectors have no three-way order, which the ranges' default asks for.
    std::ranges::sort(vertices, std::less());
    const auto repeated = std::ranges::unique(vertices);
    vertices.erase(repeated.begin(), repeated.end());

    TileGeometry geometry;
    geometry.mHoldsMoved = holdsMoved;
    geometry.mVertices.reserve(3 * vertices.size());
    for (const osg::Vec3f& vertex : vertices) {
        geometry.mVertices.insert(geometry.mVertices.end(), { vertex.x(), vertex.y(), vertex.z() });
    }
    geometry.mIndices.reserve(3 * triangles.size());
    geometry.mAreas.reserve(triangles.size());
    for (const GroundTriangle& triangle : triangles) {
        geometry.mAreas.push_back(triangle.mArea);
        for (const osg::Vec3f& vertex : triangle.mVertices) {
            const auto at = std::ranges::lower_bound(vertices, vertex, std::less());
            assert(at != vertices.end());
            geometry.mIndices.push_back(static_cast<std::int32_t>(at - vertices.begin()));
        }
    }

    std::ranges::sort(water, [](const WaterPlane& lhs, const WaterPlane& rhs) {
        return std::tie(lhs.mMin, lhs.mMax, lhs.mLevel) < std::tie(rhs.mMin, rhs.mMax, rhs.mLevel);
    });
    geometry.mWater = std::move(water);
    return geometry;
}
} // namespace Nav
