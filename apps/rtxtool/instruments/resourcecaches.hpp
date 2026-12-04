#pragma once

#include <cstdint>
#include <span>
#include <string>
#include <vector>

#include <components/resource/cachestats.hpp>

namespace DetourNavigator
{
    struct AsyncNavMeshUpdaterStats;
}

namespace Resource
{
    class ResourceSystem;
}

namespace RtxTool
{
    /// One of the game's resource caches as its stats name it (`Resource::reportStats`'s prefix) and what it counted.
    struct NamedCacheStats
    {
        std::string mName;
        Resource::CacheStats mStats;
    };

    /// Every cache `resources` reports that has loaded anything, in the order its stats list them: read through
    /// `Resource::ResourceSystem::reportStats`, the profiler's own route, so a cache it reports is one this reads.
    std::vector<NamedCacheStats> readResourceCaches(const Resource::ResourceSystem& resources);

    /// **What the game's caches hold at one moment**: each resource cache's entries and what they state they hold, in
    /// the order the stats list them; the navigator's tiles, a cache under the same budget that the resource system's
    /// stats leave out; and what all of them hold together against the one budget.
    struct CachesHeld
    {
        struct Cache
        {
            std::string mName;
            std::uint64_t mEntries = 0;
            std::uint64_t mBytes = 0;

            bool operator==(const Cache&) const = default;
        };

        std::vector<Cache> mResources{};
        std::uint64_t mNavigatorBytes = 0;
        std::uint64_t mNavigatorUsedTiles = 0;
        std::uint64_t mNavigatorKeptTiles = 0;
        std::uint64_t mBudgetHeld = 0;
        std::uint64_t mBudgetBytes = 0;

        bool operator==(const CachesHeld&) const = default;
    };

    /// **What the game's caches were asked since the game started**: each resource cache's asks, how many it answered,
    /// what it loaded, how much of that it had held before and let go, how many asks waited on a load in flight and how
    /// many entries it let go; the navigator's asks, what its cache answered, what the tile store answered of the rest
    /// and the tiles Recast made that the store was handed; and the looks for room under the budget that found
    /// everything in use. Counts that only grow, so two readings' difference (`since`) is what the span between asked.
    struct CacheAsks
    {
        struct Cache
        {
            std::string mName;
            std::uint64_t mAsks = 0;
            std::uint64_t mHits = 0;
            std::uint64_t mLoaded = 0;
            std::uint64_t mReloaded = 0;
            std::uint64_t mCoalesced = 0;
            std::uint64_t mExpired = 0;

            bool operator==(const Cache&) const = default;
        };

        std::vector<Cache> mResources{};
        std::uint64_t mNavigatorAsks = 0;
        std::uint64_t mNavigatorHits = 0;
        std::uint64_t mNavigatorStoreReads = 0;
        std::uint64_t mNavigatorStoreWrites = 0;
        std::uint64_t mStarvedLooks = 0;

        bool operator==(const CacheAsks&) const = default;

        /// What was asked between `earlier` and this reading, a later one: each cache's against the one of its name,
        /// and whole where `earlier` names none, a cache that had loaded nothing yet.
        CacheAsks since(const CacheAsks& earlier) const;
    };

    struct GameCaches
    {
        CachesHeld mHeld;
        CacheAsks mAsked;
    };

    /// What the budget the caches stand under holds and may, and how often a look for room found none.
    struct CacheBudgetRead
    {
        std::uint64_t mHeld = 0;
        std::uint64_t mBytes = 0;
        std::uint64_t mStarvedLooks = 0;
    };

    /// The two readings out of what the game's own stats state.
    GameCaches gameCachesOf(std::span<const NamedCacheStats> resources,
        const DetourNavigator::AsyncNavMeshUpdaterStats& navigator, const CacheBudgetRead& budget);

    /// The two readings of the game now: `resources`' caches and budget, and the navigator's tiles as `navigator`
    /// states them.
    GameCaches readGameCaches(
        Resource::ResourceSystem& resources, const DetourNavigator::AsyncNavMeshUpdaterStats& navigator);

    /// The caches as one line: each resource cache `<name> loaded <n> (<r> again) of <g> asks, <c> waited on a load in
    /// flight, holds <b> MiB`, what a run's loaders read, how much of it a cache that kept more would have saved, and
    /// what each keeps now; then `the navigator's tiles <f> found of <g> asks, <r> read from their store and <w> handed
    /// to it, holds <b> MiB in <u> used and <k> kept`; then what they hold together of the budget and the looks that
    /// found no room. `asked` is a reading from the game's start or two readings' difference.
    std::string describeCaches(const CachesHeld& held, const CacheAsks& asked);
}
