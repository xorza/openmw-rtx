#include "findnearestposition.hpp"

#include <DetourNavMesh.h>
#include <DetourNavMeshQuery.h>

namespace Nav {
std::optional<osg::Vec3f> findNearestPosition(
    const dtNavMeshQuery& navMeshQuery,
    const osg::Vec3f& position,
    const osg::Vec3f& halfExtents,
    const Flags includeFlags
) {
    dtQueryFilter queryFilter;
    queryFilter.setIncludeFlags(includeFlags);

    dtPolyRef polygon = 0;
    osg::Vec3f nearest;
    const dtStatus status
        = navMeshQuery.findNearestPoly(position.ptr(), halfExtents.ptr(), &queryFilter, &polygon, nearest.ptr());
    if (dtStatusFailed(status) || polygon == 0) {
        return std::nullopt;
    }
    return nearest;
}
} // namespace Nav
