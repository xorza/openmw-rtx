#include "findnearestposition.hpp"

#include <components/nav/graph/graphsearch.hpp>
#include <components/nav/graph/searchfilter.hpp>

namespace Nav {
std::optional<osg::Vec3f> findNearestPosition(
    const GraphSearch& search,
    const osg::Vec3f& position,
    const osg::Vec3f& halfExtents,
    const Flags includeFlags
) {
    const std::optional<GraphPlace> nearest = search.findNearest(position, halfExtents, SearchFilter(includeFlags));
    return nearest.has_value() ? std::optional(nearest->mPlace) : std::nullopt;
}
} // namespace Nav
