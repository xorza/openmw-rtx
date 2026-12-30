#include "tilegeometry.hpp"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstdint>
#include <functional>
#include <tuple>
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

void TileGeometry::clear() {
    mVertices.clear();
    mIndices.clear();
    mAreas.clear();
    mWater.clear();
    mLinks.clear();
    mHoldsMoved = false;
}

void setGround(TileGeometry& geometry, std::vector<GroundTriangle>& triangles) {
    std::erase_if(triangles, [](const GroundTriangle& triangle) { return !isNumber(triangle); });

    std::vector<osg::Vec3f>& vertices = geometry.mVertices;
    vertices.clear();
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

    geometry.mIndices.clear();
    geometry.mIndices.reserve(3 * triangles.size());
    geometry.mAreas.clear();
    geometry.mAreas.reserve(triangles.size());
    for (const GroundTriangle& triangle : triangles) {
        geometry.mAreas.push_back(triangle.mArea);
        for (const osg::Vec3f& vertex : triangle.mVertices) {
            const auto at = std::ranges::lower_bound(vertices, vertex, std::less());
            assert(at != vertices.end());
            geometry.mIndices.push_back(static_cast<std::int32_t>(at - vertices.begin()));
        }
    }

    std::ranges::sort(geometry.mWater, [](const WaterPlane& lhs, const WaterPlane& rhs) {
        return std::tie(lhs.mMin, lhs.mMax, lhs.mLevel) < std::tie(rhs.mMin, rhs.mMax, rhs.mLevel);
    });
}
} // namespace Nav
