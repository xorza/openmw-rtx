#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string_view>

#include <components/contentstore/key.hpp>
#include <components/contentstore/store.hpp>
#include <components/nav/tile/tilemesh.hpp>

#include "placeindex.hpp"
#include "tilepack.hpp"

namespace Disk {
class FileSystem;
}

namespace Threads {
class ThreadSystem;
}

namespace Nav {
/// The folder the navigator's tiles stand in under the user's cache directory.
inline constexpr std::string_view sTileStoreFolder = "navmesh";

/// The tiles the navigator generates, kept across sessions in a content store under a key of what made
/// each, so every profile shares the tiles its content shares (`docs/navigator.md`, "The navigator's
/// tiles in the content store").
///
/// **What play builds is a file a tile, and what is built ahead of play a file a place**, with an index of the
/// content's places that says which of them holds a tile (`PlaceIndex`). Nothing is held in memory: every ask reaches
/// the disk.
///
/// Any thread's.
class TileStore {
public:
    /// What a key and the tile it names are made by: the key's layout, the gathering of a tile's ground, and the stages
    /// of its build. `DetourNavigatorTileVersionTest` holds it, and the folder the tiles stand in is named by it.
    static constexpr std::uint32_t sVersion = 16;

    /// @param directory where the store stands, made if it is not there.
    TileStore(Threads::ThreadSystem& threads, Disk::FileSystem& disk, const std::filesystem::path& directory);

    /// Where the tiles of `content` are, or nothing where its places were not all built.
    std::optional<PlaceIndex> readIndex(const ContentStore::Key& content);

    /// Says that `places` are all there is of `content`.
    void writeIndex(const ContentStore::Key& content, const PlaceIndex& places);

    /// Whether the place is stored, with nothing of it read.
    bool holdsPlace(const ContentStore::Key& place);

    /// Files `tiles`, each of a key of its own, as one place.
    void writePlace(const ContentStore::Key& place, std::span<const StoredTile> tiles);

    /// The tiles of a place. Empty where the file went, or does not read and is discarded.
    TilePack readPlace(const ContentStore::Key& place);

    /// A tile of play's own. One that does not read is discarded, and written once it is built again.
    std::optional<TileMesh> readTile(const ContentStore::Key& tile);

    void write(const ContentStore::Key& key, TileBlock mesh);

    /// Waits until every write handed so far is on disk, or counted as failed.
    void flush();

    /// `flush` for `patience` at most, answering how many writes are left.
    std::size_t flushFor(std::chrono::milliseconds patience);

    ContentStore::Stats getStats();

private:
    ContentStore::Store mStore;

    void write(const ContentStore::Key& key, std::uint32_t kind, ByteBuffer payload);
};
} // namespace Nav
