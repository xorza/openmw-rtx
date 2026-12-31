#include "tilebytes.hpp"

#include <algorithm>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <new>
#include <span>
#include <vector>

#include <DetourAlloc.h>
#include <DetourNavMesh.h>
#include <DetourNavMeshBuilder.h>

#include <components/nav/types/areatype.hpp>
#include <components/nav/types/flags.hpp>
#include <components/nav/types/link.hpp>

#include "agentvoxels.hpp"
#include "buildsettings.hpp"
#include "settingsutils.hpp"
#include "tilemesh.hpp"

namespace Nav {
namespace {
Flags getFlags(const std::uint8_t area) {
    switch (area) {
        case AreaType_ground:
            return Flag_walk;
        case AreaType_water:
            return Flag_swim;
        case AreaType_door:
            return Flag_openDoor;
        case AreaType_pathgrid:
            return Flag_usePathgrid;
        default:
            return Flag_none;
    }
}
} // namespace

void DetourFree::operator()(std::uint8_t* const bytes) const {
    dtFree(bytes);
}

Result<TileBytes, BuildError> makeTileBytes(
    const TileMesh& mesh,
    const std::span<const Link> links,
    const AgentVoxels& size,
    const TilePosition& position,
    const BuildSettings& settings
) {
    assert(!mesh.isEmpty());
    const TileMeshView view = mesh.view();

    // The corner a tile and its neighbour share is worked out alike in both.
    const float side = static_cast<float>(settings.mTileSize) * settings.mCellSize;
    const float x = static_cast<float>(position.x()) * side;
    const float y = static_cast<float>(position.y()) * side;

    std::vector<float> detailVertices(view.mDetailVertices.begin(), view.mDetailVertices.end());
    for (std::size_t i = 0; i < detailVertices.size(); i += 3) {
        detailVertices[i] += x;
        detailVertices[i + 2] += y;
    }
    std::vector<Flags> flags(view.mAreas.size());
    std::ranges::transform(view.mAreas, flags.begin(), getFlags);

    const float radius = static_cast<float>(size.mRadius) * settings.mCellSize;
    std::vector<float> linkEnds;
    std::vector<std::uint8_t> linkAreas;
    std::vector<Flags> linkFlags;
    linkEnds.reserve(6 * links.size());
    linkAreas.reserve(links.size());
    linkFlags.reserve(links.size());
    for (const Link& link : links) {
        for (const osg::Vec3f& place : { link.mStart, link.mEnd }) {
            const osg::Vec3f end = toNavMeshCoordinates(settings, place);
            linkEnds.insert(linkEnds.end(), { end.x(), end.y(), end.z() });
        }
        linkAreas.push_back(link.mArea);
        linkFlags.push_back(getFlags(link.mArea));
    }
    const std::vector<float> linkRadii(links.size(), radius);
    const std::vector<std::uint8_t> linkWays(links.size(), 0);

    dtNavMeshCreateParams params{};
    params.verts = view.mVertices.data();
    params.vertCount = static_cast<std::int32_t>(view.mVertices.size() / 3);
    params.polys = view.mPolygons.data();
    params.polyFlags = flags.data();
    params.polyAreas = view.mAreas.data();
    params.polyCount = static_cast<std::int32_t>(view.mAreas.size());
    params.nvp = static_cast<std::int32_t>(TileMesh::sPolygonVertices);
    params.detailMeshes = view.mDetailMeshes.data();
    params.detailVerts = detailVertices.data();
    params.detailVertsCount = static_cast<std::int32_t>(view.mDetailVertices.size() / 3);
    params.detailTris = view.mDetailTriangles.data();
    params.detailTriCount = static_cast<std::int32_t>(view.mDetailTriangles.size() / 4);
    params.offMeshConVerts = linkEnds.data();
    params.offMeshConRad = linkRadii.data();
    params.offMeshConFlags = linkFlags.data();
    params.offMeshConAreas = linkAreas.data();
    params.offMeshConDir = linkWays.data();
    params.offMeshConCount = static_cast<std::int32_t>(links.size());
    params.tileX = position.x();
    params.tileY = position.y();
    params.bmin[0] = x;
    params.bmin[1] = view.mMinHeight;
    params.bmin[2] = y;
    params.bmax[0] = static_cast<float>(position.x() + 1) * side;
    params.bmax[1] = view.mMaxHeight;
    params.bmax[2] = static_cast<float>(position.y() + 1) * side;
    params.walkableHeight = static_cast<float>(size.mHeight) * settings.mCellHeight;
    params.walkableRadius = radius;
    params.walkableClimb = settings.mMaxClimb * settings.mRecastScaleFactor;
    params.cs = settings.mCellSize;
    params.ch = settings.mCellHeight;
    params.buildBvTree = true;

    // What it refuses but for memory is a mesh with nothing in it, or indices out of a tile's reach: `TileMesh` holds
    // neither.
    std::uint8_t* data = nullptr;
    std::int32_t dataSize = 0;
    if (!dtCreateNavMeshData(&params, &data, &dataSize)) {
        throw std::bad_alloc();
    }
    TileBytes bytes{ .mData{ data }, .mSize = dataSize };
    if (reinterpret_cast<const dtMeshHeader*>(data)->polyCount > settings.mMaxPolygons) {
        return Err{ BuildError::TooManyPolygons };
    }
    return bytes;
}
} // namespace Nav
