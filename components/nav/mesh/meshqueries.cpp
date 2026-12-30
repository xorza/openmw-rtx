#include "meshqueries.hpp"

#include <stdexcept>

#include "detoursettings.hpp"

namespace Nav {
MeshQueries::MeshQueries(const dtNavMesh& mesh, const DetourSettings& settings, const std::size_t tilesMost)
    : mIslands(tilesMost)
    , mPolygons(settings.mMaxPolygonPathSize)
    , mCorners(3 * settings.mMaxSmoothPathSize) {
    constexpr std::int32_t nearestNodes = 1024;
    if (dtStatusFailed(mWhole.init(&mesh, settings.mMaxNavMeshQueryNodes))
        || dtStatusFailed(mNearest.init(&mesh, nearestNodes))) {
        throw std::runtime_error("Failed to make a navigation mesh's queries");
    }
}
} // namespace Nav
