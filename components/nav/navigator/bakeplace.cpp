#include "bakeplace.hpp"

#include <algorithm>
#include <cassert>
#include <cstdint>
#include <utility>
#include <vector>

#include <components/common/language/result.hpp>
#include <components/contentstore/key.hpp>
#include <components/debug/debuglog.hpp>
#include <components/nav/scene/scene.hpp>
#include <components/nav/store/placeindex.hpp>
#include <components/nav/store/tilekey.hpp>
#include <components/nav/tile/builderror.hpp>
#include <components/nav/tile/tilebuilder.hpp>
#include <components/nav/tile/tilegeometry.hpp>
#include <components/nav/tile/tilemesh.hpp>
#include <components/nav/tile/tileposition.hpp>
#include <components/nav/tile/voxelfield.hpp>

namespace Nav {
namespace {
void warn(const BuildError error) {
    Log(Debug::Warning) << "A tile of the navigation mesh could not be prepared, and is left to play: "
                        << nameOf(error);
}

/// Adds to `built` the tile that each of `sizes` has on `ground`.
void buildTiles(
    const Ground& ground,
    const std::span<const AgentVoxels> sizes,
    TileBuilder& builder,
    std::vector<StoredTile>& built
) {
    const Result<VoxelField, BuildError> field = builder.fillVoxels(ground.mGeometry);
    if (!field.isOk()) {
        warn(field.error());
        return;
    }
    for (const AgentVoxels& size : sizes) {
        Result<TileMesh, BuildError> mesh = builder.buildPolygons(field.value(), ground.mGeometry.mWater, size);
        if (!mesh.isOk()) {
            warn(mesh.error());
            continue;
        }
        built.push_back({ .mKey = makeTileKey(ground.mKey, size), .mMesh = std::move(mesh.value()) });
    }
}
} // namespace

std::optional<std::vector<Ground>> gatherPlace(
    const Scene& scene,
    const TileRange& tiles,
    const BuildSettings& settings,
    const std::stop_token& stop
) {
    const TileRange standing = getIntersection(tiles, scene.getRange());
    std::vector<Ground> grounds;
    Scene::GatherBuffers buffers;
    for (std::int32_t x = standing.mBegin.x(); x < standing.mEnd.x(); ++x) {
        for (std::int32_t y = standing.mBegin.y(); y < standing.mEnd.y(); ++y) {
            if (stop.stop_requested()) {
                return std::nullopt;
            }
            TileGeometry geometry;
            if (!scene.gather(TilePosition(x, y), buffers, geometry) || geometry.isEmpty()) {
                continue;
            }
            assert(!geometry.mHoldsMoved);
            const ContentStore::Key key = digestGeometry(geometry, settings);
            if (std::ranges::find(grounds, key, &Ground::mKey) == grounds.end()) {
                grounds.push_back({ .mKey = key, .mGeometry = std::move(geometry) });
            }
        }
    }
    return grounds;
}

std::optional<StoredPlace> bakePlace(
    const std::span<const Ground> grounds,
    const std::span<const AgentVoxels> sizes,
    const BuildSettings& settings,
    TileStore& store,
    const std::stop_token& stop
) {
    StoredPlace place;
    place.mTiles.reserve(grounds.size() * sizes.size());
    for (const Ground& ground : grounds) {
        for (const AgentVoxels& size : sizes) {
            place.mTiles.push_back(makeTileKey(ground.mKey, size));
        }
    }
    std::ranges::sort(place.mTiles);
    assert(std::ranges::adjacent_find(place.mTiles) == place.mTiles.end() && "a size was given twice");
    place.mKey = makePlaceKey(place.mTiles);
    if (place.mTiles.empty() || store.holdsPlace(place.mKey)) {
        return place;
    }

    TileBuilder builder(settings);
    std::vector<StoredTile> built;
    built.reserve(place.mTiles.size());
    for (const Ground& ground : grounds) {
        if (stop.stop_requested()) {
            return std::nullopt;
        }
        buildTiles(ground, sizes, builder, built);
    }
    store.writePlace(place.mKey, built);
    return place;
}
} // namespace Nav
