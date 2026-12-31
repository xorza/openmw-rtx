#pragma once

#include <cstdint>
#include <vector>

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

    /// `tiles` in any order, each key once.
    explicit TilePack(std::vector<StoredTile> tiles);

    /// Null where the pack has no such tile.
    const TileMesh* find(const ContentStore::Key& tile) const;

    /// What it takes of the heap, for the budget.
    std::uint64_t getHeldBytes() const;

private:
    /// By key.
    std::vector<StoredTile> mTiles;
};
} // namespace Nav
