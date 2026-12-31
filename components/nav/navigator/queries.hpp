#pragma once

#include <optional>
#include <vector>

#include <osg/Vec3f>

#include <components/nav/mesh/pathrequest.hpp>
#include <components/nav/types/flags.hpp>

namespace Nav {
struct AgentBounds;
class Navigator;

/// Fills `path` with the way `request` asks for, over the mesh of `agentBounds`: with nothing where it has no answer.
FoundPath findPath(
    const Navigator& navigator,
    const AgentBounds& agentBounds,
    const PathRequest& request,
    std::vector<osg::Vec3f>& path
);

/**
 * @brief findRandomPointAroundCircle returns random location on navmesh within the reach of specified location.
 * @param agentBounds defines which navmesh to use.
 * @param start is a position where the search starts.
 * @param maxRadius limit maximum distance from start.
 * @param includeFlags setup allowed navmesh areas.
 * @return not empty optional with position if point is found and empty optional if point is not found.
 */
std::optional<osg::Vec3f> findRandomPointAroundCircle(
    const Navigator& navigator,
    const AgentBounds& agentBounds,
    const osg::Vec3f& start,
    const float maxRadius,
    const Flags includeFlags,
    float (*prng)()
);

/**
 * @brief raycast finds farest navmesh point from start on a line from start to end that has path from start.
 * @param agentBounds defines which navmesh to use.
 * @param start of the line
 * @param end of the line
 * @param includeFlags setup allowed navmesh areas.
 * @return not empty optional with position if point is found and empty optional if point is not found.
 */
std::optional<osg::Vec3f> raycast(
    const Navigator& navigator,
    const AgentBounds& agentBounds,
    const osg::Vec3f& start,
    const osg::Vec3f& end,
    const Flags includeFlags
);

/**
 * @brief findNearestNavMeshPosition finds nearest position on navmesh within given area having given flags.
 * @param agentBounds defines which navmesh to use.
 * @param position is a center of the search area.
 * @param searchAreaHalfExtents defines AABB like area around given postion.
 * @param includeFlags setup allowed navmesh areas.
 * @return not empty optional with position if position is found and empty optional if position is not found.
 */
std::optional<osg::Vec3f> findNearestNavMeshPosition(
    const Navigator& navigator,
    const AgentBounds& agentBounds,
    const osg::Vec3f& position,
    const osg::Vec3f& searchAreaHalfExtents,
    const Flags includeFlags
);
} // namespace Nav
