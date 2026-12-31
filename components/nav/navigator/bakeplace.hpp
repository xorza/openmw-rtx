#pragma once

#include <optional>
#include <span>
#include <stop_token>
#include <vector>

#include <components/contentstore/key.hpp>
#include <components/nav/store/placeindex.hpp>
#include <components/nav/store/tilestore.hpp>
#include <components/nav/tile/agentvoxels.hpp>
#include <components/nav/tile/tilegeometry.hpp>
#include <components/nav/tile/tilerange.hpp>

namespace Nav {
struct BuildSettings;
class Scene;

/// Ground some tile of a place has. Tiles of equal ground are one, as those of a flooded room with nothing but its
/// water are.
struct Ground {
    ContentStore::Key mKey;
    TileGeometry mGeometry;
};

/// The ground of each of `tiles` that something stands in, or nothing where `stop` was asked for. Nothing of `scene`
/// has moved.
std::optional<std::vector<Ground>> gatherPlace(
    const Scene& scene,
    const TileRange& tiles,
    const BuildSettings& settings,
    const std::stop_token& stop
);

/// Keys the tile that each of `sizes` has on each of `grounds`, and builds and stores the place they make up unless
/// `store` holds it.
///
/// Says what the place holds, with no tile where there is no ground, or nothing where `stop` was asked for before it
/// was stored.
std::optional<StoredPlace> bakePlace(
    std::span<const Ground> grounds,
    std::span<const AgentVoxels> sizes,
    const BuildSettings& settings,
    TileStore& store,
    const std::stop_token& stop
);
} // namespace Nav
