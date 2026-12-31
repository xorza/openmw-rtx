#pragma once

#include <algorithm>
#include <cstdint>
#include <optional>

#include <osg/Vec2d>
#include <osg/Vec2f>
#include <osg/Vec2i>

namespace Nav {
struct TileBounds {
    osg::Vec2f mMin;
    osg::Vec2f mMax;

    bool operator==(const TileBounds&) const = default;
};

inline std::optional<TileBounds> getIntersection(const TileBounds& a, const TileBounds& b) noexcept {
    const float minX = std::max(a.mMin.x(), b.mMin.x());
    const float maxX = std::min(a.mMax.x(), b.mMax.x());
    if (minX > maxX) {
        return std::nullopt;
    }
    const float minY = std::max(a.mMin.y(), b.mMin.y());
    const float maxY = std::min(a.mMax.y(), b.mMax.y());
    if (minY > maxY) {
        return std::nullopt;
    }
    return TileBounds{ .mMin = osg::Vec2f(minX, minY), .mMax = osg::Vec2f(maxX, maxY) };
}

/// The square of the cell at `position`, `size` to a side, measured from `corner`.
inline TileBounds makeCellBounds(const osg::Vec2i& position, const std::int32_t size, const osg::Vec2d& corner) {
    const osg::Vec2d low = osg::Vec2d(position.x(), position.y()) * size - corner;
    return TileBounds{ .mMin = osg::Vec2f(low), .mMax = osg::Vec2f(low + osg::Vec2d(size, size)) };
}
} // namespace Nav
