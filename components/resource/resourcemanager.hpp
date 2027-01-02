#pragma once

#include <atomic>
#include <cstdint>
#include <memory>
#include <string>
#include <type_traits>

#include <osg/Node>
#include <osg/ref_ptr>

#include <components/vfs/pathutil.hpp>

#include "budgetedobjectcache.hpp"
#include "cachebudget.hpp"
#include "objectcache.hpp"

namespace VFS {
class Manager;
}

namespace osg {
class Stats;
class State;
} // namespace osg

namespace Resource {

class BaseResourceManager {
public:
    virtual ~BaseResourceManager() = default;
    virtual void updateCache(double referenceTime) = 0;
    virtual void clearCache() = 0;
    virtual void setExpiryDelay(double expiryDelay) = 0;
    virtual void reportStats(std::uint32_t frameNumber, osg::Stats* stats) const = 0;
    virtual void releaseGLObjects(osg::State* state) = 0;
};

/// @brief Base class for managers of an object cache.
/// @par This base class implements clearing of the cache, but populating it and what it's used for is up to the
/// individual sub classes.
///
/// **By time it keeps what the game builds from memory, and is given no file system**: what is read from files is kept
/// by a budget (`docs/memory.md`), through `GenericBudgetedResourceManager`.
///
/// @tparam Cache what keeps the values: upstream's `GenericObjectCache` by time, or the fork's
///         `BudgetedObjectCache` by a `CacheBudget`.
template <class KeyType, class ValueType, class Cache = GenericObjectCache<KeyType, ValueType>>
class GenericResourceManager : public BaseResourceManager {
public:
    using CacheType = Cache;

    explicit GenericResourceManager(double expiryDelay)
        requires std::is_default_constructible_v<Cache>
        : mCache(std::make_unique<CacheType>())
        , mExpiryDelay(expiryDelay) {}

    explicit GenericResourceManager(CacheBudget& budget)
        requires std::is_constructible_v<Cache, CacheBudget&>
        : mCache(std::make_unique<CacheType>(budget))
        , mExpiryDelay(0.0) {}

    ~GenericResourceManager() override = default;

    /// Clear cache entries that have not been referenced for longer than expiryDelay.
    void updateCache(double referenceTime) override {
        mCache->update(referenceTime, mExpiryDelay.load(std::memory_order_relaxed));
    }

    /// Clear all cache entries.
    void clearCache() override { mCache->clear(); }

    /// Drops the entry `key` names, where the cache holds one: a holder keeps the object, and the
    /// next ask loads it again.
    void removeFromCache(const auto& key) { mCache->removeFromObjectCache(key); }

    /// How long to keep objects in cache after no longer being referenced.
    void setExpiryDelay(double expiryDelay) final { mExpiryDelay.store(expiryDelay, std::memory_order_relaxed); }

    double getExpiryDelay() const { return mExpiryDelay.load(std::memory_order_relaxed); }

    void reportStats(std::uint32_t frameNumber, osg::Stats* stats) const override {}

    void releaseGLObjects(osg::State* state) override {
        // Only meaningful for caches whose values are GL-backed; see objectcache.hpp.
        if constexpr (requires { mCache->releaseGLObjects(state); }) {
            mCache->releaseGLObjects(state);
        }
    }

protected:
    std::unique_ptr<CacheType> mCache;

    /// Written on the main thread (`Scene::testExteriorCells`) and read on the preloader's worker (`updateCache`):
    /// one value, no ordering with anything else.
    std::atomic<double> mExpiryDelay;
};

/// Caching a scene graph is the common case, so it gets a name rather than the
/// same template arguments at every use.
template <class KeyType>
using NodeResourceManager = GenericResourceManager<KeyType, osg::ref_ptr<osg::Node>>;

/// The same by name.
template <class ValueType>
using ResourceManager = GenericResourceManager<std::string, ValueType>;

/// A manager of what is read from the virtual file system, kept by a budget.
template <class KeyType, class ValueType>
class GenericBudgetedResourceManager
    : public GenericResourceManager<KeyType, ValueType, BudgetedObjectCache<KeyType, ValueType>> {
public:
    GenericBudgetedResourceManager(const VFS::Manager* vfs, CacheBudget& budget)
        : GenericResourceManager<KeyType, ValueType, BudgetedObjectCache<KeyType, ValueType>>(budget)
        , mVFS(vfs) {}

    const VFS::Manager* getVFS() const { return mVFS; }

protected:
    const VFS::Manager* mVFS;
};

template <class KeyType>
using BudgetedNodeResourceManager = GenericBudgetedResourceManager<KeyType, osg::ref_ptr<osg::Node>>;

template <class ValueType>
using BudgetedResourceManager = GenericBudgetedResourceManager<std::string, ValueType>;

} // namespace Resource
