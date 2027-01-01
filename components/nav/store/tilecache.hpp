#pragma once

#include <atomic>
#include <cstddef>
#include <memory>

#include <components/contentstore/key.hpp>
#include <components/nav/tile/tilemesh.hpp>
#include <components/resource/budgetedobjectcache.hpp>
#include <components/resource/cachebudget.hpp>

#include "placeindex.hpp"
#include "tilecachestats.hpp"
#include "tilepack.hpp"

namespace Nav {
class TileStore;

/// The packs read or built of late, over the store they come from, which leave before any other cache's entry
/// (`docs/memory.md`, "The navigator's tiles stand under the one budget and yield first"). Any thread's.
class TileCache {
public:
    /// @param store null for nowhere. It and `budget` outlive this.
    /// @param places where the tiles built ahead of play are in `store`.
    TileCache(TileStore* store, Resource::CacheBudget& budget, PlaceIndex places = {});

    /// The tile, which keeps the pack it lies in, from memory or else the disk. Null where it must be built.
    std::shared_ptr<const TileBlock> find(const ContentStore::Key& tile);

    /// Keeps a tile that play built, and files it.
    void keep(const ContentStore::Key& tile, TileMesh mesh);

    TileCacheStats getStats() const;

private:
    using Pack = std::shared_ptr<const TilePack>;

    TileStore* const mStore;
    const PlaceIndex mPlaces;

    /// A place's under the place's key, and a tile of play's own under the tile's.
    Resource::BudgetedObjectCache<ContentStore::Key, Pack> mPacks;

    std::atomic<std::size_t> mAsked = 0;
    std::atomic<std::size_t> mFound = 0;
    std::atomic<std::size_t> mBuilt = 0;

    std::shared_ptr<const TileBlock> findStored(const ContentStore::Key& tile);

    /// The pack of `mesh` alone, or the one that another thread kept of the same tile.
    Pack keepAlone(const ContentStore::Key& tile, TileMesh mesh);
};
} // namespace Nav
