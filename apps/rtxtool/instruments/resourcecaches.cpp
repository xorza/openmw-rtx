#include "resourcecaches.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <format>
#include <utility>

#include <osg/Stats>
#include <osg/ref_ptr>

#include <components/detournavigator/stats.hpp>
#include <components/resource/cachebudget.hpp>
#include <components/resource/resourcesystem.hpp>
#include <components/rtx/common/mebibytes.hpp>

namespace RtxTool
{
    namespace
    {
        constexpr std::string_view sLoaded = " Loaded";

        std::size_t attribute(const osg::Stats& stats, std::uint32_t frame, const std::string& name)
        {
            double value = 0.0;
            stats.getAttribute(frame, name, value);
            return static_cast<std::size_t>(value);
        }
    }

    std::vector<NamedCacheStats> readResourceCaches(const Resource::ResourceSystem& resources)
    {
        const osg::ref_ptr<osg::Stats> stats = new osg::Stats("resource caches", 1);
        const std::uint32_t frame = stats->getLatestFrameNumber();
        resources.reportStats(frame, stats.get());

        std::vector<NamedCacheStats> caches;
        const osg::Stats::AttributeMap& reported = std::as_const(*stats).getAttributeMap(frame);
        for (const auto& [name, value] : reported)
        {
            if (!name.ends_with(sLoaded) || value <= 0.0)
                continue;
            const std::string prefix = name.substr(0, name.size() - sLoaded.size());
            caches.push_back(NamedCacheStats{ .mName = prefix,
                .mStats = Resource::CacheStats{ .mSize = attribute(*stats, frame, prefix + " Count"),
                    .mGet = attribute(*stats, frame, prefix + " Get"),
                    .mHit = attribute(*stats, frame, prefix + " Hit"),
                    .mExpired = attribute(*stats, frame, prefix + " Expired"),
                    .mLoaded = attribute(*stats, frame, prefix + " Loaded"),
                    .mCoalesced = attribute(*stats, frame, prefix + " Coalesced"),
                    .mReloaded = attribute(*stats, frame, prefix + " Reloaded"),
                    .mBytes = attribute(*stats, frame, prefix + " Bytes") } });
        }
        return caches;
    }

    CacheAsks CacheAsks::since(const CacheAsks& earlier) const
    {
        CacheAsks asked{ .mResources = {},
            .mNavigatorAsks = mNavigatorAsks - earlier.mNavigatorAsks,
            .mNavigatorHits = mNavigatorHits - earlier.mNavigatorHits,
            .mNavigatorStoreReads = mNavigatorStoreReads - earlier.mNavigatorStoreReads,
            .mNavigatorStoreWrites = mNavigatorStoreWrites - earlier.mNavigatorStoreWrites,
            .mStarvedLooks = mStarvedLooks - earlier.mStarvedLooks };
        asked.mResources.reserve(mResources.size());
        for (const Cache& cache : mResources)
        {
            const auto before = std::ranges::find(earlier.mResources, cache.mName, &Cache::mName);
            const Cache none;
            const Cache& from = before == earlier.mResources.end() ? none : *before;
            asked.mResources.push_back(Cache{ .mName = cache.mName,
                .mAsks = cache.mAsks - from.mAsks,
                .mHits = cache.mHits - from.mHits,
                .mLoaded = cache.mLoaded - from.mLoaded,
                .mReloaded = cache.mReloaded - from.mReloaded,
                .mCoalesced = cache.mCoalesced - from.mCoalesced,
                .mExpired = cache.mExpired - from.mExpired });
        }
        return asked;
    }

    GameCaches gameCachesOf(const std::span<const NamedCacheStats> resources,
        const DetourNavigator::AsyncNavMeshUpdaterStats& navigator, const CacheBudgetRead& budget)
    {
        const DetourNavigator::NavMeshTilesCacheStats& tiles = navigator.mCache;
        GameCaches caches{
            .mHeld = CachesHeld{ .mResources = {},
                .mNavigatorBytes = tiles.mNavMeshCacheSize,
                .mNavigatorUsedTiles = tiles.mUsedNavMeshTiles,
                .mNavigatorKeptTiles = tiles.mCachedNavMeshTiles,
                .mBudgetHeld = budget.mHeld,
                .mBudgetBytes = budget.mBytes },
            .mAsked = CacheAsks{ .mResources = {},
                .mNavigatorAsks = tiles.mGetCount,
                .mNavigatorHits = tiles.mHitCount,
                .mNavigatorStoreReads = navigator.mStoreHits,
                .mNavigatorStoreWrites = navigator.mStoreWrites,
                .mStarvedLooks = budget.mStarvedLooks },
        };
        caches.mHeld.mResources.reserve(resources.size());
        caches.mAsked.mResources.reserve(resources.size());
        for (const NamedCacheStats& cache : resources)
        {
            caches.mHeld.mResources.push_back(CachesHeld::Cache{
                .mName = cache.mName, .mEntries = cache.mStats.mSize, .mBytes = cache.mStats.mBytes });
            caches.mAsked.mResources.push_back(CacheAsks::Cache{ .mName = cache.mName,
                .mAsks = cache.mStats.mGet,
                .mHits = cache.mStats.mHit,
                .mLoaded = cache.mStats.mLoaded,
                .mReloaded = cache.mStats.mReloaded,
                .mCoalesced = cache.mStats.mCoalesced,
                .mExpired = cache.mStats.mExpired });
        }
        return caches;
    }

    GameCaches readGameCaches(
        Resource::ResourceSystem& resources, const DetourNavigator::AsyncNavMeshUpdaterStats& navigator)
    {
        const Resource::CacheBudget& budget = resources.getCacheBudget();
        return gameCachesOf(readResourceCaches(resources), navigator,
            CacheBudgetRead{
                .mHeld = budget.getHeld(), .mBytes = budget.getBytes(), .mStarvedLooks = budget.getStarvedLooks() });
    }

    std::string describeCaches(const CachesHeld& held, const CacheAsks& asked)
    {
        std::string out;
        for (const CacheAsks::Cache& cache : asked.mResources)
        {
            const auto holds = std::ranges::find(held.mResources, cache.mName, &CachesHeld::Cache::mName);
            out += std::format("{} loaded {} ({} again) of {} asks, {} waited on a load in flight, holds {:.1f} MiB; ",
                cache.mName, cache.mLoaded, cache.mReloaded, cache.mAsks, cache.mCoalesced,
                Rtx::mebibytes(holds == held.mResources.end() ? 0 : holds->mBytes));
        }
        if (out.empty())
            out = "no cache loaded anything; ";
        return out
            + std::format(
                "the navigator's tiles {} found of {} asks, {} read from their store and {} handed to it, holds "
                "{:.1f} MiB in {} used and {} kept; together {:.1f} MiB of a budget of {:.1f} MiB, {} looks for room "
                "finding all in use",
                asked.mNavigatorHits, asked.mNavigatorAsks, asked.mNavigatorStoreReads, asked.mNavigatorStoreWrites,
                Rtx::mebibytes(held.mNavigatorBytes), held.mNavigatorUsedTiles, held.mNavigatorKeptTiles,
                Rtx::mebibytes(held.mBudgetHeld), Rtx::mebibytes(held.mBudgetBytes), asked.mStarvedLooks);
    }
}
