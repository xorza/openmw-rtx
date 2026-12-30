#pragma once

#include <components/contentstore/key.hpp>

namespace Nav {
struct AgentVoxels;
struct BuildSettings;
struct TileGeometry;

/// A digest of all a tile is built from but its walker, taken once for every size that asks for the tile.
ContentStore::Key digestGeometry(const TileGeometry& geometry, const BuildSettings& settings);

/// The key of the tile a walker of `size` has on the ground `geometry` digests, which the cache and the store keep
/// it under. Equal ground has one key wherever it lies.
ContentStore::Key makeTileKey(const ContentStore::Key& geometry, const AgentVoxels& size);
} // namespace Nav
