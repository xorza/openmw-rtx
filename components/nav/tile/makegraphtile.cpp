#include "makegraphtile.hpp"

#include <algorithm>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>
#include <utility>
#include <vector>

#include <osg/Vec3f>

#include <components/nav/types/link.hpp>

#include "agentvoxels.hpp"
#include "buildsettings.hpp"
#include "settingsutils.hpp"
#include "tilemesh.hpp"

namespace Nav {
Result<GraphTile, BuildError> makeGraphTile(
    const TileMesh& mesh,
    const std::span<const Link> links,
    const AgentVoxels& size,
    const TilePosition& position,
    const BuildSettings& settings
) {
    assert(!mesh.isEmpty());
    const TileMeshView view = mesh.view();

    // The corner a tile and its neighbour share is worked out alike in both.
    const float side = getTileSize(settings);
    const osg::Vec3f min(
        static_cast<float>(position.x()) * side, view.mMinHeight, static_cast<float>(position.y()) * side
    );
    const osg::Vec3f max(
        static_cast<float>(position.x() + 1) * side, view.mMaxHeight, static_cast<float>(position.y() + 1) * side
    );
    const float climb = toNavMeshCoordinates(settings, settings.mMaxClimb);

    float lowest = std::numeric_limits<float>::max();
    float highest = -lowest;
    for (std::size_t i = 1; i < view.mDetailVertices.size(); i += 3) {
        lowest = std::min(lowest, view.mDetailVertices[i]);
        highest = std::max(highest, view.mDetailVertices[i]);
    }
    const auto startsHere = [&](const osg::Vec3f& start) {
        return start.x() >= min.x() && start.x() < max.x() && start.z() >= min.z() && start.z() < max.z()
            && start.y() >= lowest - climb && start.y() <= highest + climb;
    };
    std::vector<GraphConnection> connections;
    for (const Link& link : links) {
        const osg::Vec3f start = toNavMeshCoordinates(settings, link.mStart);
        if (startsHere(start)) {
            connections.push_back(
                { .mStart = start, .mEnd = toNavMeshCoordinates(settings, link.mEnd), .mArea = link.mArea }
            );
        }
    }

    const std::size_t polygons = view.mAreas.size() + connections.size();
    if (std::cmp_greater(polygons, settings.mMaxPolygons)) {
        return Err{ BuildError::TooManyPolygons };
    }
    if (view.mVertices.size() / 3 + 2 * connections.size() > std::numeric_limits<std::uint16_t>::max()) {
        return Err{ BuildError::TooManyCorners };
    }
    return GraphTile(
        GraphTileSource{ .mPlace = position,
            .mMin = min,
            .mMax = max,
            .mCellSize = settings.mCellSize,
            .mCellHeight = settings.mCellHeight,
            .mClimb = climb,
            .mRadius = static_cast<float>(size.mRadius) * settings.mCellSize,
            .mVertices = view.mVertices,
            .mPolygons = view.mPolygons,
            .mAreas = view.mAreas,
            .mDetails = view.mDetailMeshes,
            .mDetailVertices = view.mDetailVertices,
            .mDetailTriangles = view.mDetailTriangles,
            .mConnections = connections }
    );
}
} // namespace Nav
