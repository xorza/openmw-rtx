#pragma once

#include <algorithm>
#include <cstdint>
#include <optional>

#include <glm/vec2.hpp>
#include <osg/Vec2i>

namespace Nav {
struct TileBounds {
    glm::vec2 mMin;
    glm::vec2 mMax;

    bool operator==(const TileBounds&) const = default;
};

inline std::optional<TileBounds> getIntersection(const TileBounds& a, const TileBounds& b) noexcept {
    const float minX = std::max(a.mMin.x, b.mMin.x);
    const float maxX = std::min(a.mMax.x, b.mMax.x);
    if (minX > maxX) {
        return std::nullopt;
    }
    const float minY = std::max(a.mMin.y, b.mMin.y);
    const float maxY = std::min(a.mMax.y, b.mMax.y);
    if (minY > maxY) {
        return std::nullopt;
    }
    return TileBounds{ .mMin = glm::vec2(minX, minY), .mMax = glm::vec2(maxX, maxY) };
}

/// The square of the cell at `position`, `size` to a side, measured from `corner`.
inline TileBounds makeCellBounds(const osg::Vec2i& position, const std::int32_t size, const glm::dvec2& corner) {
    const glm::dvec2 low = glm::dvec2(position.x(), position.y()) * static_cast<double>(size) - corner;
    return TileBounds{ .mMin = glm::vec2(low), .mMax = glm::vec2(low + glm::dvec2(size, size)) };
}
} // namespace Nav
