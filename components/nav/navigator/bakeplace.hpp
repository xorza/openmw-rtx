#pragma once

#include <optional>
#include <span>
#include <stop_token>

#include <components/nav/store/tilestore.hpp>
#include <components/nav/tile/agentvoxels.hpp>
#include <components/nav/tile/tilerange.hpp>

namespace Nav {
struct BuildSettings;
class Scene;

/// Keys every one of `tiles` that something stands in, at each of `sizes`, and builds and stores the place they make up
/// unless `store` holds it. Nothing of `scene` has moved.
///
/// Says what the place holds, with no tile where nothing stands in it, or nothing where `stop` was asked for before it
/// was stored.
std::optional<StoredPlace> bakePlace(
    const Scene& scene,
    const TileRange& tiles,
    std::span<const AgentVoxels> sizes,
    const BuildSettings& settings,
    TileStore& store,
    const std::stop_token& stop
);
} // namespace Nav
