#include "meshqueries.hpp"

#include <cstddef>

#include <components/nav/graph/tilegraph.hpp>

#include "detoursettings.hpp"

namespace Nav {
namespace {
constexpr std::size_t sNearestNodes = 1024;
}

MeshQueries::MeshQueries(const TileGraph& graph, const DetourSettings& settings)
    : mGraph(graph)
    , mWhole(graph, static_cast<std::size_t>(settings.mMaxNavMeshQueryNodes))
    , mNearest(graph, sNearestNodes)
    , mIslands(graph.getTilesMost())
    , mPolygons(settings.mMaxPolygonPathSize)
    , mCorners(settings.mMaxSmoothPathSize) {}
} // namespace Nav
