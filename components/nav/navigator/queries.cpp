#include "queries.hpp"

#include <components/nav/mesh/navmesh.hpp> // IWYU pragma: keep: completes the mesh the navigator hands out

#include "navigator.hpp"

namespace Nav {
FoundPath findPath(
    const Navigator& navigator,
    const AgentBounds& agentBounds,
    const PathRequest& request,
    std::vector<osg::Vec3f>& path
) {
    const auto navMesh = navigator.getNavMesh(agentBounds);
    if (navMesh == nullptr) {
        path.clear();
        return { .mStatus = Status::NavMeshNotFound };
    }
    return navMesh->query()->findPath(agentBounds.mHalfExtents, request, path);
}

std::optional<osg::Vec3f> findRandomPointAroundCircle(
    const Navigator& navigator,
    const AgentBounds& agentBounds,
    const osg::Vec3f& start,
    const float maxRadius,
    const Flags includeFlags,
    float (*prng)()
) {
    const auto navMesh = navigator.getNavMesh(agentBounds);
    return navMesh != nullptr
        ? navMesh->query()->findRandomNear(agentBounds.mHalfExtents, start, maxRadius, includeFlags, prng)
        : std::nullopt;
}

std::optional<osg::Vec3f> raycast(
    const Navigator& navigator,
    const AgentBounds& agentBounds,
    const osg::Vec3f& start,
    const osg::Vec3f& end,
    const Flags includeFlags
) {
    const auto navMesh = navigator.getNavMesh(agentBounds);
    return navMesh != nullptr ? navMesh->query()->raycast(agentBounds.mHalfExtents, start, end, includeFlags)
                              : std::nullopt;
}

std::optional<osg::Vec3f> findNearestNavMeshPosition(
    const Navigator& navigator,
    const AgentBounds& agentBounds,
    const osg::Vec3f& position,
    const osg::Vec3f& searchAreaHalfExtents,
    const Flags includeFlags
) {
    const auto navMesh = navigator.getNavMesh(agentBounds);
    return navMesh != nullptr ? navMesh->query()->findNearest(position, searchAreaHalfExtents, includeFlags)
                              : std::nullopt;
}
} // namespace Nav
