#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <span>
#include <string_view>
#include <vector>

#include <components/contentstore/key.hpp>
#include <components/contentstore/store.hpp>
#include <components/nav/tile/tilemesh.hpp>

namespace Nav {
/// The folder the navigator's tiles stand in under the user's cache directory.
inline constexpr std::string_view sTileStoreFolder = "navmesh";

/// A tile and the key it is kept under (`makeTileKey`).
struct StoredTile {
    ContentStore::Key mKey;
    TileMesh mMesh;
};

/// A place of the game that was built ahead of play, by its key (`makePlaceKey`) and its tiles' keys.
struct StoredPlace {
    ContentStore::Key mKey;

    /// In order, each once.
    std::vector<ContentStore::Key> mTiles;
};

/// The tiles the navigator generates, kept across sessions in a content store under a key of what made
/// each, so every profile shares the tiles its content shares (`docs/navigator.md`, "The navigator's
/// tiles in the content store").
///
/// **What play builds is a file a tile, and what is built ahead of play a file a place**, with an index of the
/// content's places that says which of them holds a tile. The index alone is held in memory: every other ask is the
/// store reader's, which reaches the disk.
///
/// Any thread's, but for the index, which is read or written before another thread asks for a tile.
class TileStore {
public:
    /// What a key and the tile it names are made by: the key's layout, the gathering of a tile's ground, the stages of
    /// its build, and Recast. `DetourNavigatorTileVersionTest` holds it, and the folder the tiles stand in is named by
    /// it.
    static constexpr std::uint32_t sVersion = 6;

    /// @param directory where the store stands, made if it is not there.
    explicit TileStore(const std::filesystem::path& directory);

    /// Whether the places of `content` were all built, whose index then tells `read` where a tile is.
    bool readIndex(const ContentStore::Key& content);

    /// Says that `places` are all there is of `content`, and tells `read` where their tiles are.
    void writeIndex(const ContentStore::Key& content, std::span<const StoredPlace> places);

    /// Whether the place is stored, with nothing of it read.
    bool holdsPlace(const ContentStore::Key& place);

    /// Files `tiles`, each of a key of its own, as one place.
    void writePlace(const ContentStore::Key& place, std::span<const StoredTile> tiles);

    /// The tile stored under `key`, or null. It is one of `found`, which is what was read for it: all of its place, or
    /// itself alone. What does not read is discarded, and written once it is built again.
    const TileMesh* read(const ContentStore::Key& key, std::vector<StoredTile>& found);

    void write(const ContentStore::Key& key, const TileMesh& mesh);

    /// Waits until every write handed so far is on disk, or counted as failed.
    void flush();

    /// `flush` for `patience` at most, answering how many writes are left.
    std::size_t flushFor(std::chrono::milliseconds patience);

    ContentStore::Stats getStats();

private:
    struct IndexedTile {
        ContentStore::Key mKey;

        /// Which of `mPlaces` holds it.
        std::uint32_t mPlace = 0;
    };

    ContentStore::Store mStore;

    std::vector<ContentStore::Key> mPlaces;

    /// By key, a tile once.
    std::vector<IndexedTile> mIndex;

    bool readPlace(const ContentStore::Key& place, std::vector<StoredTile>& found);

    void write(const ContentStore::Key& key, std::uint32_t kind, Misc::ByteBuffer payload);
};
} // namespace Nav
