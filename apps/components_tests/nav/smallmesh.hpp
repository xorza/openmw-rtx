#pragma once

#include <cassert>
#include <cstdint>
#include <optional>
#include <span>
#include <utility>

#include <glm/vec3.hpp>
#include <osg/Vec3f>

#include <components/nav/graph/graphsearch.hpp>
#include <components/nav/graph/polygonref.hpp>
#include <components/nav/graph/searchfilter.hpp>
#include <components/nav/mesh/navmesh.hpp>
#include <components/nav/tile/makegraphtile.hpp>
#include <components/nav/tile/settingsutils.hpp>
#include <components/nav/tile/tilearea.hpp>
#include <components/nav/tile/tilegeometry.hpp>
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
    NavMesh mMesh{ mSettings, sTilesMost };

    SmallMesh() { moveTo({ 0, 0 }); }

    void moveTo(const TilePosition& centre) {
        mMesh.setArea(
            { .mCentre = centre,
                .mReach = TileReach::holdingAtMost(sTilesMost),
                .mLoaded = { .mBegin = { -100, -100 }, .mEnd = { 100, 100 } } }
        );
    }

    /// Puts the first tile of `scene` at `tile`, with the `links` that start or end there or in its border.
    void put(const TilePosition& tile, const VoxelScene& scene, const std::span<const Link> links = {}) {
        const TileMesh mesh = build(scene);
        if (mesh.isEmpty()) {
            mMesh.putEmpty(tile);
            return;
        }
        TileGeometry geometry = scene.gather(0);
        geometry.mLinks.assign(links.begin(), links.end());
        auto made = makeGraphTile(TileBlock(mesh), geometry, sPerson, tile, mSettings);
        assert(made.isOk());
        mMesh.put(std::move(made.value()));
    }

    /// The polygon of the ground at `place`.
    PolygonRef getPolygon(const osg::Vec3f& place) const {
        const glm::vec3 where = toNavMeshCoordinates(mSettings, place);
        const SearchFilter filter(Flag_walk | Flag_swim | Flag_openDoor | Flag_usePathgrid);
        const auto queries = mMesh.query();
        const GraphSearch search(queries->getGraph(), 1);
        const std::optional<GraphPlace> on = search.findNearest(where, glm::vec3(1, 1, 1), filter);
        assert(on.has_value() && "no ground there");
        return on->mPolygon;
    }
};
} // namespace Nav::Tests
