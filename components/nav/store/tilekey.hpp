#pragma once

#include <span>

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

/// The key of a place that holds `tiles`, which are in order and each there once: a place where nothing changed keeps
/// its key, whatever changed elsewhere.
ContentStore::Key makePlaceKey(std::span<const ContentStore::Key> tiles);

/// Adds what of `settings` a tile's ground is keyed by. The swim height is in the walker's voxels, and the most
/// polygons only refuses a tile.
void addSettings(ContentStore::Digest& digest, const BuildSettings& settings);
} // namespace Nav
