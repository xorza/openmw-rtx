#pragma once

#include <cstddef>
#include <cstdint>
#include <list>
#include <map>
#include <memory>
#include <mutex>
#include <optional>

#include <components/contentstore/key.hpp>
#include <components/resource/cachebudget.hpp>

#include "preparednavmeshdata.hpp"

namespace DetourNavigator
{
    struct NavMeshTilesCacheStats;

    /// The navigation mesh tiles prepared for recast meshes, kept by the caches' byte budget
    /// (`Resource::CacheBudget`): a tile anything uses stays, and one nothing uses stays until the caches pass their
    /// budget, when the least recently used of the unused tiles goes before any other cache's entry
    /// (`docs/architecture.md`, "The navigator's tiles stand under the one budget and yield first"). Each under the
    /// key the tile store files it by (`NavMeshTileStore::keyOf`), with no copy of the recast mesh it was made from
    /// (`docs/architecture.md`, "A kept tile is filed under the tile store's key").
    class NavMeshTilesCache final : private Resource::BudgetedCache
    {
    public:
        struct Item
        {
            /// Under the cache's lock, as every count of it is.
            std::int64_t mUseCount;
            ContentStore::Key mKey;
            std::unique_ptr<PreparedNavMeshData> mPreparedNavMeshData;
            std::size_t mSize;

            /// The budget's stamp of when it was last let go of, which orders the free items.
            std::uint64_t mUsed = 0;

            Item(const ContentStore::Key& key, std::size_t size)
                : mUseCount(0)
                , mKey(key)
                , mSize(size)
            {
            }
        };

        using ItemIterator = std::list<Item>::iterator;

        class Value
        {
        public:
            Value()
                : mOwner(nullptr)
                , mIterator()
            {
            }

            Value(NavMeshTilesCache& owner, ItemIterator iterator)
                : mOwner(&owner)
                , mIterator(iterator)
            {
            }

            Value(const Value& other) = delete;

            Value(Value&& other) noexcept
                : mOwner(other.mOwner)
                , mIterator(other.mIterator)
            {
                other.mOwner = nullptr;
            }

            ~Value()
            {
                if (mOwner)
                    mOwner->releaseItem(mIterator);
            }

            Value& operator=(const Value& other) = delete;

            Value& operator=(Value&& other) noexcept
            {
                if (mOwner)
                    mOwner->releaseItem(mIterator);

                mOwner = other.mOwner;
                mIterator = other.mIterator;

                other.mOwner = nullptr;

                return *this;
            }

            const PreparedNavMeshData& get() const { return *mIterator->mPreparedNavMeshData; }

            explicit operator bool() const { return mOwner; }

        private:
            NavMeshTilesCache* mOwner;
            ItemIterator mIterator;
        };

        /// @param budget what the caches of the process may hold, which outlives this.
        explicit NavMeshTilesCache(Resource::CacheBudget& budget);
        ~NavMeshTilesCache();

        NavMeshTilesCache(const NavMeshTilesCache&) = delete;
        NavMeshTilesCache& operator=(const NavMeshTilesCache&) = delete;

        Value get(const ContentStore::Key& key);

        Value set(const ContentStore::Key& key, std::unique_ptr<PreparedNavMeshData>&& value);

        NavMeshTilesCacheStats getStats() const;

    private:
        Resource::CacheBudget& mBudget;
        mutable std::mutex mMutex;
        std::size_t mUsedNavMeshDataSize = 0;
        std::size_t mFreeNavMeshDataSize = 0;
        std::size_t mHitCount = 0;
        std::size_t mGetCount = 0;
        std::list<Item> mBusyItems;

        /// The items nothing uses, the most recently let go of first.
        std::list<Item> mFreeItems;

        /// What evictions took since the last `destroyEvicted`, which the budget's worker destroys.
        std::list<Item> mEvictedItems;

        /// A tree, since a table's rehash is taken under the lock a frame's look for room waits on.
        std::map<ContentStore::Key, ItemIterator> mValues;

        std::optional<std::uint64_t> oldestUnheld() final;
        bool evictOldest(std::uint64_t used) final;
        std::uint64_t destroyEvicted() final;

        void acquireItemUnsafe(ItemIterator iterator);

        void releaseItem(ItemIterator iterator);
    };
}
