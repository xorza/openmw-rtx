#pragma once

#include <optional>

#include <osg/Vec3f>

#include <components/nav/types/flags.hpp>

namespace Nav {
class GraphSearch;

std::optional<osg::Vec3f> raycast(
    const GraphSearch& search,
    const osg::Vec3f& halfExtents,
    const osg::Vec3f& start,
    const osg::Vec3f& end,
    const Flags includeFlags
);
} // namespace Nav
