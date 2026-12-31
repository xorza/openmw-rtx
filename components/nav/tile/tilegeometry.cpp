#include "tilegeometry.hpp"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstdint>
#include <tuple>
#include <vector>

#include <glm/vec3.hpp>

#include <components/common/math/glmcompare.hpp> // IWYU pragma: keep: glm's operator<=>, which the sorts call

namespace Nav {
namespace {
bool isNumber(const GroundTriangle& triangle) {
    return std::ranges::all_of(triangle.mVertices, [](const glm::vec3& vertex) {
        return !std::isnan(vertex.x) && !std::isnan(vertex.y) && !std::isnan(vertex.z);
    });
}

/// With one nought, where -0 equals 0 and is other bytes.
glm::vec3 withOneNought(const glm::vec3& vertex) {
    return glm::vec3(vertex.x + 0.0f, vertex.y + 0.0f, vertex.z + 0.0f);
}

/// Leaves the triangles of numbers alone, in order, and adds their corners to `vertices`.
void prepare(std::vector<GroundTriangle>& triangles, std::vector<glm::vec3>& vertices) {
    std::erase_if(triangles, [](const GroundTriangle& triangle) { return !isNumber(triangle); });
    for (GroundTriangle& triangle : triangles) {
        for (glm::vec3& vertex : triangle.mVertices) {
            vertex = withOneNought(vertex);
            vertices.push_back(vertex);
        }
    }
    std::ranges::sort(triangles, [](const GroundTriangle& lhs, const GroundTriangle& rhs) {
        return std::tie(lhs.mArea, lhs.mVertices) < std::tie(rhs.mArea, rhs.mVertices);
    });
}

void addTriangles(TileGeometry& geometry, const std::vector<GroundTriangle>& triangles) {
    const std::vector<glm::vec3>& vertices = geometry.mVertices;
    for (const GroundTriangle& triangle : triangles) {
        geometry.mAreas.push_back(triangle.mArea);
        for (const glm::vec3& vertex : triangle.mVertices) {
            const auto at = std::ranges::lower_bound(vertices, vertex);
            assert(at != vertices.end());
            geometry.mIndices.push_back(static_cast<std::int32_t>(at - vertices.begin()));
        }
    }
}
} // namespace

void TileGeometry::clear() {
    mVertices.clear();
    mIndices.clear();
    mAreas.clear();
    mLandTriangles = 0;
    mWater.clear();
    mLinks.clear();
    mHoldsMoved = false;
}

void setGround(TileGeometry& geometry, std::vector<GroundTriangle>& land, std::vector<GroundTriangle>& objects) {
    std::vector<glm::vec3>& vertices = geometry.mVertices;
    vertices.clear();
    vertices.reserve(3 * (land.size() + objects.size()));
    prepare(land, vertices);
    prepare(objects, vertices);
    std::ranges::sort(vertices);
    const auto repeated = std::ranges::unique(vertices);
    vertices.erase(repeated.begin(), repeated.end());

    geometry.mIndices.clear();
    geometry.mIndices.reserve(3 * (land.size() + objects.size()));
    geometry.mAreas.clear();
    geometry.mAreas.reserve(land.size() + objects.size());
    addTriangles(geometry, land);
    addTriangles(geometry, objects);
    geometry.mLandTriangles = static_cast<std::uint32_t>(land.size());

    std::ranges::sort(geometry.mWater, [](const WaterPlane& lhs, const WaterPlane& rhs) {
        return std::tie(lhs.mMin, lhs.mMax, lhs.mLevel) < std::tie(rhs.mMin, rhs.mMax, rhs.mLevel);
    });
}
} // namespace Nav
