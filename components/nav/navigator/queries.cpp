#include "queries.hpp"

#include <components/nav/mesh/findnearestposition.hpp>
#include <components/nav/mesh/findpath.hpp>
#include <components/nav/mesh/findrandompointaroundcircle.hpp>
#include <components/nav/mesh/navmesh.hpp> // IWYU pragma: keep: completes the mesh the navigator hands out
#include <components/nav/mesh/raycast.hpp>
#include <components/nav/tile/settingsutils.hpp>

#include "navigator.hpp"
#include "settings.hpp"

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
    const auto queries = navMesh->query();
    return findPath(*queries, navigator.getSettings().mRecast, agentBounds.mHalfExtents, request, path);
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
    if (!navMesh) {
        return std::nullopt;
    }
    const Settings& settings = navigator.getSettings();
    const auto query = navMesh->query();
    const auto result = Nav::findRandomPointAroundCircle(
        query->mWhole, toNavMeshCoordinates(settings.mRecast, agentBounds.mHalfExtents),
        toNavMeshCoordinates(settings.mRecast, start), toNavMeshCoordinates(settings.mRecast, maxRadius), includeFlags,
        prng
    );
    if (!result) {
        return std::nullopt;
    }
    return std::optional<osg::Vec3f>(fromNavMeshCoordinates(settings.mRecast, *result));
}

std::optional<osg::Vec3f> raycast(
    const Navigator& navigator,
    const AgentBounds& agentBounds,
    const osg::Vec3f& start,
    const osg::Vec3f& end,
    const Flags includeFlags
) {
    const auto navMesh = navigator.getNavMesh(agentBounds);
    if (navMesh == nullptr) {
        return std::nullopt;
    }
    const Settings& settings = navigator.getSettings();
    const auto query = navMesh->query();
    const auto result = Nav::raycast(
        query->mWhole, toNavMeshCoordinates(settings.mRecast, agentBounds.mHalfExtents),
        toNavMeshCoordinates(settings.mRecast, start), toNavMeshCoordinates(settings.mRecast, end), includeFlags
    );
    if (!result) {
        return std::nullopt;
    }
    return fromNavMeshCoordinates(settings.mRecast, *result);
}

std::optional<osg::Vec3f> findNearestNavMeshPosition(
    const Navigator& navigator,
    const AgentBounds& agentBounds,
    const osg::Vec3f& position,
    const osg::Vec3f& searchAreaHalfExtents,
    const Flags includeFlags
) {
    const auto navMesh = navigator.getNavMesh(agentBounds);
    if (navMesh == nullptr) {
        return std::nullopt;
    }

    const Settings& settings = navigator.getSettings();
    const auto query = navMesh->query();
    const auto result = findNearestPosition(
        query->mWhole, toNavMeshCoordinates(settings.mRecast, position),
        toNavMeshCoordinates(settings.mRecast, searchAreaHalfExtents), includeFlags
    );
    if (!result) {
        return std::nullopt;
    }
    return fromNavMeshCoordinates(settings.mRecast, *result);
}
} // namespace Nav
