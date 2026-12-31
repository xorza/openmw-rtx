#include "raycast.hpp"

#include <array>
#include <span>

#include <components/nav/graph/graphsearch.hpp>
#include <components/nav/graph/polygonref.hpp>
#include <components/nav/graph/searchfilter.hpp>

namespace Nav {
std::optional<osg::Vec3f> raycast(
    const GraphSearch& search,
    const osg::Vec3f& halfExtents,
    const osg::Vec3f& start,
    const osg::Vec3f& end,
    const Flags includeFlags
) {
    const SearchFilter filter(includeFlags);
    const std::optional<GraphPlace> on = search.findNearest(start, halfExtents, filter);
    if (!on.has_value()) {
        return std::nullopt;
    }
    std::array<PolygonRef, 16> buffer{};
    const std::span<const PolygonRef> crossed
        = search.raycast({ .mPolygon = on->mPolygon, .mPlace = start }, end, filter, buffer);
    if (crossed.empty()) {
        return std::nullopt;
    }
    return search.getNearestOn(crossed.back(), end);
}
} // namespace Nav
