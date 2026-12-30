#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string_view>

#include <components/contentstore/key.hpp>
#include <components/contentstore/store.hpp>

namespace Nav {
class TileMesh;

/// The folder the navigator's tiles stand in under the user's cache directory.
inline constexpr std::string_view sNavMeshTileStoreFolder = "navmesh";

/// The tiles the navigator generates, kept across sessions in a content store under a key of what made
/// each, so every profile shares the tiles its content shares (`docs/navigator.md`, "The navigator's
/// tiles in the content store"). Nothing is held in memory: every ask is the store reader's, which reaches
/// the disk, and 95 to 98 % of tiles are small enough that a store holding them would load them all.
class NavMeshTileStore {
public:
    /// What a key and the tile it names are made by: the key's layout, the gathering of a tile's ground, the stages of
    /// its build, and Recast. `DetourNavigatorTileVersionTest` holds it, and the folder the tiles stand in is named by
    /// it.
    static constexpr std::uint32_t sVersion = 6;

    /// @param directory where the store stands, made if it is not there.
    explicit NavMeshTileStore(const std::filesystem::path& directory);

    /// The tile stored under `key` (`makeTileKey`), or nothing. A payload that does not read is discarded, and the tile
    /// made again in its place is written.
    std::optional<TileMesh> read(const ContentStore::Key& key);

    /// Whether a tile is stored under `key`, with nothing of it read.
    bool holds(const ContentStore::Key& key);

    void write(const ContentStore::Key& key, const TileMesh& mesh);

    /// Waits until every write handed so far is on disk, or counted as failed.
    void flush();

    ContentStore::Stats getStats();

private:
    ContentStore::Store mStore;
};
} // namespace Nav
