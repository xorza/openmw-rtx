#pragma once

#include <cassert>
#include <cstdint>
#include <span>
#include <utility>

#include <DetourNavMesh.h>
#include <DetourNavMeshQuery.h>
#include <osg/Vec3f>

#include <components/nav/mesh/navmesh.hpp>
#include <components/nav/tile/settingsutils.hpp>
#include <components/nav/tile/tilearea.hpp>
#include <components/nav/tile/tilebytes.hpp>
#include <components/nav/tile/tilemesh.hpp>
#include <components/nav/types/link.hpp>

#include "settings.hpp"
#include "voxelscene.hpp"

namespace Nav::Tests {
/// A place told in voxels, in the game's units.
inline osg::Vec3f at(const float x, const float y, const float z = 0) {
    return osg::Vec3f(x, y, z) * sVoxel;
}

/// The mesh of a person, of two tiles any way from the player's.
struct SmallMesh {
    static constexpr std::int32_t sTilesMost = 21;

    BuildSettings mSettings = makeGameSettings();
    NavMesh mMesh{ mSettings, makeSettings().mDetour, sTilesMost };

    SmallMesh() { moveTo({ 0, 0 }); }

    void moveTo(const TilePosition& centre) {
        mMesh.setArea(
            { .mCentre = centre,
                .mReach = TileReach::holdingAtMost(sTilesMost),
                .mLoaded = { .mBegin = { -100, -100 }, .mEnd = { 100, 100 } } }
        );
    }

    /// Puts the first tile of `scene` at `tile`.
    void put(const TilePosition& tile, const VoxelScene& scene, const std::span<const Link> links = {}) {
        const TileMesh mesh = build(scene);
        if (mesh.isEmpty()) {
            mMesh.putEmpty(tile);
            return;
        }
        auto bytes = makeTileBytes(mesh, links, sPerson, tile, mSettings);
        assert(bytes.isOk());
        mMesh.put(tile, std::move(bytes.value()));
    }

    /// The polygon of the ground at `place`.
    dtPolyRef getPolygon(const osg::Vec3f& place) const {
        const osg::Vec3f where = toNavMeshCoordinates(mSettings, place);
        const osg::Vec3f reach(1, 1, 1);
        const dtQueryFilter filter;
        dtPolyRef polygon = 0;
        mMesh.query()->mWhole.findNearestPoly(where.ptr(), reach.ptr(), &filter, &polygon, nullptr);
        assert(polygon != 0 && "no ground there");
        return polygon;
    }
};
} // namespace Nav::Tests
