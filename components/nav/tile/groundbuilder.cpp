#include "groundbuilder.hpp"

#include <algorithm>
#include <bit>
#include <cassert>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <tuple>

#include <components/common/math/glmcompare.hpp> // IWYU pragma: keep: glm's operator<=> for the water planes

#include "tilegeometry.hpp"

namespace Nav {
namespace {
bool isNumber(const GroundTriangle& triangle) {
    return std::ranges::all_of(triangle.mVertices, [](const glm::vec3& vertex) {
        return !std::isnan(vertex.x) && !std::isnan(vertex.y) && !std::isnan(vertex.z);
    });
}

std::uint32_t hashVertex(const glm::vec3& vertex) {
    const auto x = std::bit_cast<std::uint32_t>(vertex.x);
    const auto y = std::bit_cast<std::uint32_t>(vertex.y);
    const auto z = std::bit_cast<std::uint32_t>(vertex.z);
    // Spread matching exponent bits apart before taking the high bits of the Fibonacci hash.
    return (x ^ std::rotl(y, 11) ^ std::rotl(z, 22)) * 0x9e3779b9u;
}
} // namespace

void GroundBuilder::addTriangles(const std::span<const GroundTriangle> triangles) {
    if (triangles.empty()) {
        return;
    }
    const auto shift = std::numeric_limits<std::uint32_t>::digits - std::countr_zero(mSlots.size());
    for (const GroundTriangle& triangle : triangles) {
        if (!isNumber(triangle)) {
            continue;
        }
        Triangle& next = mTriangles.emplace_back();
        next.mArea = triangle.mArea;
        for (std::size_t i = 0; i < triangle.mVertices.size(); ++i) {
            // Positive and negative zero must also agree in the tile key.
            const glm::vec3 vertex = triangle.mVertices[i] + 0.0f;
            // A slot can still name a previous tile's corner. The sort below folds any duplicates left by collisions.
            std::uint32_t& slot = mSlots[hashVertex(vertex) >> shift];
            if (slot >= mCorners.size() || mCorners[slot].mVertex != vertex) {
                slot = static_cast<std::uint32_t>(mCorners.size());
                mCorners.push_back({ .mVertex = vertex, .mIndex = slot });
            }
            next.mIndices[i] = static_cast<std::int32_t>(slot);
        }
    }
}

void GroundBuilder::setGround(
    TileGeometry& geometry,
    const std::span<const GroundTriangle> land,
    const std::span<const GroundTriangle> objects
) {
    const std::size_t count = land.size() + objects.size();
    assert(count <= std::numeric_limits<std::int32_t>::max() / 3);
    const std::size_t corners = 3 * count;
    mTriangles.clear();
    mTriangles.reserve(count);
    mCorners.clear();
    mCorners.reserve(corners);
    constexpr std::size_t slotsMost = 1u << 16;
    const std::size_t slots = std::min(2 * corners, slotsMost);
    if (mSlots.size() < slots) {
        mSlots.resize(std::bit_ceil(slots));
    }
    addTriangles(land);
    geometry.mLandTriangles = static_cast<std::uint32_t>(mTriangles.size());
    addTriangles(objects);

    std::ranges::sort(mCorners, [](const Corner& lhs, const Corner& rhs) {
        const glm::vec3& a = lhs.mVertex;
        const glm::vec3& b = rhs.mVertex;
        if (a.x != b.x) {
            return a.x < b.x;
        }
        return a.y != b.y ? a.y < b.y : a.z < b.z;
    });
    // The indices first map each gathered corner to its number in coordinate order.
    auto& vertices = geometry.mVertices;
    auto& indices = geometry.mIndices;
    vertices.clear();
    vertices.reserve(mCorners.size());
    indices.reserve(3 * mTriangles.size());
    indices.resize(mCorners.size());
    for (const Corner& corner : mCorners) {
        if (vertices.empty() || vertices.back() != corner.mVertex) {
            vertices.push_back(corner.mVertex);
        }
        indices[corner.mIndex] = static_cast<std::int32_t>(vertices.size() - 1);
    }
    for (Triangle& triangle : mTriangles) {
        for (std::int32_t& index : triangle.mIndices) {
            index = indices[static_cast<std::size_t>(index)];
        }
    }

    const auto split = mTriangles.begin() + geometry.mLandTriangles;
    std::sort(mTriangles.begin(), split);
    std::sort(split, mTriangles.end());
    indices.clear();
    geometry.mAreas.clear();
    geometry.mAreas.reserve(mTriangles.size());
    for (const Triangle& triangle : mTriangles) {
        geometry.mAreas.push_back(triangle.mArea);
        for (const std::int32_t index : triangle.mIndices) {
            indices.push_back(index);
        }
    }
    std::ranges::sort(geometry.mWater, [](const WaterPlane& lhs, const WaterPlane& rhs) {
        return std::tie(lhs.mMin, lhs.mMax, lhs.mLevel) < std::tie(rhs.mMin, rhs.mMax, rhs.mLevel);
    });
}
} // namespace Nav
