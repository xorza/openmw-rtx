#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

#include <components/common/bytes/bytebuffer.hpp>
#include <components/contentstore/key.hpp>
#include <components/nav/tile/tilemesh.hpp>

namespace Nav {
/// A tile and the key it is kept under (`makeTileKey`).
struct StoredTile {
    ContentStore::Key mKey;
    TileMesh mMesh;
};

/// Tiles read and kept as one: a place's, or the one tile that play built. None for a place whose file went, so that
/// its other tiles do not ask the disk again.
class TilePack {
public:
    TilePack() = default;

    TilePack(const ContentStore::Key& key, TileMesh mesh);

    TilePack(const TilePack&) = delete;
    TilePack& operator=(const TilePack&) = delete;
    TilePack(TilePack&&) = default;
    TilePack& operator=(TilePack&&) = default;
    ~TilePack() = default;

    static ByteBuffer serialize(std::span<const StoredTile> tiles);
    static std::optional<TilePack> parse(std::span<const std::byte> bytes);

    /// Null where the pack has no such tile.
    const TileBlock* find(const ContentStore::Key& tile) const;

    /// What it takes of the heap, for the budget.
    std::uint64_t getHeldBytes() const;

private:
    struct Entry {
        ContentStore::Key mKey;
        TileBlock mMesh;
    };

    std::vector<Entry> mTiles;
    ByteBuffer mBytes;
};
} // namespace Nav
