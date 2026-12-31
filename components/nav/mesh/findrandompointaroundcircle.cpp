#include "findrandompointaroundcircle.hpp"

#include <components/nav/graph/graphsearch.hpp>
#include <components/nav/graph/searchfilter.hpp>

namespace Nav {
std::optional<osg::Vec3f> findRandomPointAroundCircle(
    GraphSearch& search,
    const osg::Vec3f& halfExtents,
    const osg::Vec3f& start,
    const float maxRadius,
    const Flags includeFlags,
    float (*prng)()
) {
    const SearchFilter filter(includeFlags);
    const std::optional<GraphPlace> on = search.findNearest(start, halfExtents, filter);
    if (!on.has_value()) {
        return std::nullopt;
    }
    return search.findRandomNear({ .mPolygon = on->mPolygon, .mPlace = start }, maxRadius, filter, prng);
}
} // namespace Nav
