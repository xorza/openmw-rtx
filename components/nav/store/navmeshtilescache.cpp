#include "navmeshtilescache.hpp"

#include <cassert>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <optional>

#include <components/nav/navigator/stats.hpp>

namespace Nav {
NavMeshTilesCache::NavMeshTilesCache(Resource::CacheBudget& budget)
    : mBudget(budget) {
    mBudget.join(*this, Resource::EvictionTurn::First);
}

NavMeshTilesCache::~NavMeshTilesCache() {
    mBudget.leave(*this);
    mBudget.remove(mBytes);
}

bool NavMeshTilesCache::get(const ContentStore::Key& key, TileMesh& mesh) {
    const std::scoped_lock lock(mMutex);

    ++mGetCount;

    const auto value = mValues.find(key);
    if (value == mValues.end()) {
        return false;
    }

    ++mHitCount;

    const auto item = value->second;
    item->mUsed = mBudget.stamp();
    mItems.splice(mItems.begin(), mItems, item);
    mesh = item->mMesh;
    return true;
}

void NavMeshTilesCache::set(const ContentStore::Key& key, const TileMesh& mesh) {
    // Made outside the lock, which a frame's look for room waits on.
    std::list<Item> made;
    const Item& item = made.emplace_back(Item{ .mKey = key, .mMesh = mesh, .mUsed = 0 });
    const std::size_t size = item.getSize();
    {
        const std::scoped_lock lock(mMutex);
        if (!mValues.emplace(key, made.begin()).second) {
            return;
        }
        made.front().mUsed = mBudget.stamp();
        mItems.splice(mItems.begin(), made);
        mBytes += size;
        mBudget.add(size);
    }

    // Outside the lock, since making room takes this cache's lock and the others'.
    mBudget.makeRoomForInsertion(size);
}

NavMeshTilesCacheStats NavMeshTilesCache::getStats() const {
    const std::scoped_lock lock(mMutex);
    return NavMeshTilesCacheStats{
        .mBytes = mBytes,
        .mTiles = mItems.size(),
        .mHitCount = mHitCount,
        .mGetCount = mGetCount,
    };
}

std::optional<std::uint64_t> NavMeshTilesCache::oldestUnheld() {
    const std::scoped_lock lock(mMutex);
    if (mItems.empty()) {
        return std::nullopt;
    }
    return mItems.back().mUsed;
}

bool NavMeshTilesCache::evictOldest(const std::uint64_t used) {
    const std::scoped_lock lock(mMutex);
    if (mItems.empty() || mItems.back().mUsed != used) {
        return false;
    }

    const Item& item = mItems.back();
    const auto value = mValues.find(item.mKey);
    assert(value != mValues.end() && "a tile no key names");
    mValues.erase(value);
    mBytes -= item.getSize();
    mBudget.remove(item.getSize());
    mEvictedItems.splice(mEvictedItems.end(), mItems, std::prev(mItems.end()));
    return true;
}

std::uint64_t NavMeshTilesCache::destroyEvicted() {
    std::list<Item> evicted;
    {
        const std::scoped_lock lock(mMutex);
        evicted.swap(mEvictedItems);
    }
    std::uint64_t bytes = 0;
    for (const Item& item : evicted) {
        bytes += item.getSize();
    }
    // Here, outside the lock.
    evicted.clear();
    return bytes;
}
} // namespace Nav
