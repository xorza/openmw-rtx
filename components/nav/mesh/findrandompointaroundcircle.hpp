#pragma once

#include <optional>

#include <osg/Vec3f>

#include <components/nav/types/flags.hpp>

namespace Nav {
class GraphSearch;

std::optional<osg::Vec3f> findRandomPointAroundCircle(
    GraphSearch& search,
    const osg::Vec3f& halfExtents,
    const osg::Vec3f& start,
    const float maxRadius,
    const Flags includeFlags,
    float (*prng)()
);
} // namespace Nav
