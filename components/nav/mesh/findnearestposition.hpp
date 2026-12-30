#pragma once

#include <optional>

#include <osg/Vec3f>

#include <components/nav/types/flags.hpp>

class dtNavMeshQuery;

namespace Nav {
/// The place on the mesh nearest to `position` for one that may use `includeFlags`, within `halfExtents` of it.
std::optional<osg::Vec3f> findNearestPosition(
    const dtNavMeshQuery& navMeshQuery,
    const osg::Vec3f& position,
    const osg::Vec3f& halfExtents,
    Flags includeFlags
);
} // namespace Nav
