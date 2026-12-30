#pragma once

#include <optional>

#include <osg/Vec3f>

#include <components/nav/types/flags.hpp>

class dtNavMeshQuery;

namespace Nav {
struct DetourSettings;

std::optional<osg::Vec3f> findRandomPointAroundCircle(
    const dtNavMeshQuery& navMeshQuery,
    const osg::Vec3f& halfExtents,
    const osg::Vec3f& start,
    const float maxRadius,
    const Flags includeFlags,
    float (*prng)()
);
} // namespace Nav
