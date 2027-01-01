#include "makegraphtile.hpp"

#include <algorithm>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <utility>
#include <vector>

#include <glm/vec3.hpp>

#include <components/nav/types/link.hpp>

#include "agentvoxels.hpp"
#include "buildsettings.hpp"
#include "landlinks.hpp"
#include "settingsutils.hpp"
#include "tilegeometry.hpp"
#include "tilemesh.hpp"

namespace Nav {
namespace {
struct HeightRange {
    float mLowest;
    float mHighest;
};

HeightRange getDetailHeights(const TileMeshView& view, const float bottom, const float cellHeight) {
    // Only corners still referenced by a polygon contribute to its detail.
    std::int32_t least = std::numeric_limits<std::int32_t>::max();
    std::int32_t most = 0;
    for (std::size_t i = 0; i < view.mAreas.size(); ++i) {
        const auto polygon = view.mPolygons.subspan(2 * TileMesh::sPolygonVertices * i, TileMesh::sPolygonVertices);
        for (const std::uint16_t corner : polygon) {
            if (corner == TileMesh::sNoVertex) {
                break;
            }
            const std::int32_t height = view.mVertices[corner].mHeight;
            least = std::min(least, height);
            most = std::max(most, height);
        }
    }
    float lowest = static_cast<float>(least) * cellHeight + bottom;
    float highest = static_cast<float>(most) * cellHeight + bottom;
    for (std::size_t i = 1; i < view.mDetailVertices.size(); i += 3) {
        lowest = std::min(lowest, view.mDetailVertices[i]);
        highest = std::max(highest, view.mDetailVertices[i]);
    }
    return { .mLowest = lowest, .mHighest = highest };
}
} // namespace

Result<GraphTile, BuildError> makeGraphTile(
    const TileBlock mesh,
    const TileGeometry& geometry,
    const AgentVoxels& size,
    const TilePosition& position,
    const BuildSettings& settings
) {
    assert(!mesh.isEmpty());
    const TileMeshView view = mesh.view();

    // The corner a tile and its neighbour share is worked out alike in both.
    const float side = getTileSize(settings);
    const glm::vec3 min(
        static_cast<float>(position.x()) * side, view.mMinHeight, static_cast<float>(position.y()) * side
    );
    const glm::vec3 max(
        static_cast<float>(position.x() + 1) * side, view.mMaxHeight, static_cast<float>(position.y() + 1) * side
    );
    const float climb = toNavMeshCoordinates(settings, settings.mMaxClimb);

    // The mesh ends a walker's radius from a wall, and its outline as much as the error further. So a link that ends at
    // the foot of a wall is on the ground of walkers of any size.
    const float linkReach = (static_cast<float>(size.mRadius) + settings.mMaxSimplificationError) * settings.mCellSize;

    const glm::vec3 detailOrigin(view.mDetailOffset, view.mMinHeight + settings.mCellHeight, view.mDetailOffset);
    std::vector<GraphConnection> connections;
    const std::vector<Link>& links = geometry.mLinks;
    if (!links.empty()) {
        const auto [lowest, highest] = getDetailHeights(view, detailOrigin.y, settings.mCellHeight);
        const auto startsHere = [&](const glm::vec3& start) {
            return getTilesAround(settings, start).contains(position) && start.y >= lowest - climb
                && start.y <= highest + climb;
        };
        const auto getArea = [&](const glm::vec3& place) {
            const TileRange tiles = getTilesAround(settings, place);
            return GraphArea{ .mFirst = tiles.mBegin, .mLast = tiles.mEnd - TilePosition(1, 1) };
        };
        connections.reserve(links.size());
        for (const Link& link : links) {
            const glm::vec3 start = toNavMeshCoordinates(settings, link.mStart);
            if (startsHere(start)) {
                const glm::vec3 end = toNavMeshCoordinates(settings, link.mEnd);
                connections.push_back(
                    { .mStart = start,
                        .mEnd = end,
                        .mArea = link.mArea,
                        .mStartTiles = getArea(start),
                        .mEndTiles = getArea(end) }
                );
            }
        }
    }

    const std::size_t polygons = view.mAreas.size() + connections.size();
    if (std::cmp_greater(polygons, settings.mMaxPolygons)) {
        return Err{ BuildError::TooManyPolygons };
    }
    if (view.mVertices.size() + 2 * connections.size() > std::numeric_limits<std::uint16_t>::max()) {
        return Err{ BuildError::TooManyCorners };
    }
    GraphTile tile(
        GraphTileSource{ .mPlace = position,
            .mMin = min,
            .mMax = max,
            .mCellSize = settings.mCellSize,
            .mCellHeight = settings.mCellHeight,
            .mClimb = climb,
            .mLinkReach = linkReach,
            .mVertices = view.mVertices,
            .mPolygons = view.mPolygons,
            .mAreas = view.mAreas,
            .mDetailOrigin = detailOrigin,
            .mDetails = view.mDetailMeshes,
            .mDetailVertices = view.mDetailVertices,
            .mDetailTriangles = view.mDetailTriangles,
            .mConnections = connections }
    );
    tile.setLandings(landLinks(tile, geometry, size, settings));
    return tile;
}
} // namespace Nav
