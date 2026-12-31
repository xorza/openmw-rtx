#pragma once

#include <optional>

#include <osg/Vec3f>

#include <components/nav/types/flags.hpp>

namespace Nav {
class GraphSearch;

/// The place on the mesh nearest to `position` for one that may use `includeFlags`, within `halfExtents` of it.
std::optional<osg::Vec3f> findNearestPosition(
    const GraphSearch& search,
    const osg::Vec3f& position,
    const osg::Vec3f& halfExtents,
    Flags includeFlags
);
} // namespace Nav
