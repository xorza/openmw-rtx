#pragma once

#include <cstddef>
#include <cstdint>
#include <list>
#include <map>
#include <mutex>
#include <optional>

#include <components/contentstore/key.hpp>
#include <components/nav/tile/tilemesh.hpp>
#include <components/resource/cachebudget.hpp>

#include "navmeshtilescachestats.hpp"

namespace Nav {
/// The tiles read or built of late, each under the key the tile store files it by (`makeTileKey`). They stay until the
/// caches pass their byte budget (`Resource::CacheBudget`), when the least recently used goes before any other cache's
/// entry (`docs/memory.md`, "The navigator's tiles stand under the one budget and yield first").
///
/// **A tile is copied in and out** (`docs/memory.md`, "A navigator's tile is copied out of its cache").
class NavMeshTilesCache final : private Resource::BudgetedCache {
public:
    struct Item {
        ContentStore::Key mKey;
        TileMesh mMesh;

        /// The budget's stamp of its last use, which orders the items.
        std::uint64_t mUsed = 0;

        std::size_t getSize() const { return sizeof(Item) + mMesh.getBytes().size(); }
    };

    /// @param budget what the caches of the process may hold, which outlives this.
    explicit NavMeshTilesCache(Resource::CacheBudget& budget);
    ~NavMeshTilesCache();

    NavMeshTilesCache(const NavMeshTilesCache&) = delete;
    NavMeshTilesCache& operator=(const NavMeshTilesCache&) = delete;

    /// Whether a tile is held under `key`, which `mesh` then is, in the memory it has.
    bool get(const ContentStore::Key& key, TileMesh& mesh);

    /// Holds `mesh` under `key`, or goes on holding the tile that is there: a key names one tile.
    void set(const ContentStore::Key& key, const TileMesh& mesh);

    NavMeshTilesCacheStats getStats() const;

private:
    Resource::CacheBudget& mBudget;
    mutable std::mutex mMutex;
    std::size_t mBytes = 0;
    std::size_t mHitCount = 0;
    std::size_t mGetCount = 0;

    /// The most recently used first.
    std::list<Item> mItems;

    /// What evictions took since the last `destroyEvicted`, which the budget's worker destroys.
    std::list<Item> mEvictedItems;

    /// A tree, since a table's rehash is taken under the lock a frame's look for room waits on.
    std::map<ContentStore::Key, std::list<Item>::iterator> mValues;

    std::optional<std::uint64_t> oldestUnheld() final;
    bool evictOldest(std::uint64_t used) final;
    std::uint64_t destroyEvicted() final;
};
} // namespace Nav
