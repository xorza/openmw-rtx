#include <array>

#include <gtest/gtest.h>

#include <apps/rtxtool/instruments/resourcecaches.hpp>
#include <components/detournavigator/stats.hpp>

namespace RtxTool
{
    namespace
    {
        /// **Each cache says what it loaded, how much of that again, of how many asks, and how many waited**, in
        /// the order given, then the navigator's tiles what they found, what the store answered and what it was
        /// handed, and what they hold and keep, then the budget; a run whose caches loaded nothing says so. And
        /// **what was asked between two readings is each count's difference, a cache by its name**: 120 - 100 asks
        /// of Node with 40 - 30 loads, and Image, which the earlier reading does not name, whole.
        TEST(RtxResourceCachesTest, eachCacheSaysWhatItLoadedAgainAndWaitedOn)
        {
            const std::array resources{
                NamedCacheStats{ .mName = "Node",
                    .mStats = { .mSize = 9,
                        .mGet = 120,
                        .mHit = 80,
                        .mExpired = 4,
                        .mLoaded = 40,
                        .mCoalesced = 3,
                        .mReloaded = 12,
                        .mBytes = 3 * 1024 * 1024 + 512 * 1024 } },
                NamedCacheStats{ .mName = "Image", .mStats = { .mGet = 7, .mLoaded = 7 } },
            };

            // 5 * 2^20 + 2^19 bytes are 5.5 MiB.
            DetourNavigator::AsyncNavMeshUpdaterStats updater;
            updater.mStoreHits = 15;
            updater.mStoreWrites = 5;
            updater.mCache = DetourNavigator::NavMeshTilesCacheStats{ .mNavMeshCacheSize = 5 * 1024 * 1024 + 512 * 1024,
                .mUsedNavMeshTiles = 12,
                .mCachedNavMeshTiles = 340,
                .mHitCount = 70,
                .mGetCount = 90 };
            const CacheBudgetRead budget{ .mHeld = 9 * 1024 * 1024, .mBytes = 64 * 1024 * 1024, .mStarvedLooks = 2 };

            const GameCaches caches = gameCachesOf(resources, updater, budget);
            EXPECT_EQ(caches.mHeld,
                (CachesHeld{ .mResources = { { .mName = "Node", .mEntries = 9, .mBytes = 3 * 1024 * 1024 + 512 * 1024 },
                                 { .mName = "Image", .mEntries = 0, .mBytes = 0 } },
                    .mNavigatorBytes = 5 * 1024 * 1024 + 512 * 1024,
                    .mNavigatorUsedTiles = 12,
                    .mNavigatorKeptTiles = 340,
                    .mBudgetHeld = 9 * 1024 * 1024,
                    .mBudgetBytes = 64 * 1024 * 1024 }));
            EXPECT_EQ(describeCaches(caches.mHeld, caches.mAsked),
                "Node loaded 40 (12 again) of 120 asks, 3 waited on a load in flight, holds 3.5 MiB; "
                "Image loaded 7 (0 again) of 7 asks, 0 waited on a load in flight, holds 0.0 MiB; "
                "the navigator's tiles 70 found of 90 asks, 15 read from their store and 5 handed to it, holds 5.5 MiB "
                "in 12 used and 340 kept; together 9.0 MiB of a budget of 64.0 MiB, 2 looks for room finding all in "
                "use");
            EXPECT_EQ(describeCaches(CachesHeld{}, CacheAsks{}),
                "no cache loaded anything; the navigator's tiles 0 found of 0 asks, 0 read from their store and 0 "
                "handed to it, holds 0.0 MiB in 0 used and 0 kept; together 0.0 MiB of a budget of 0.0 MiB, 0 looks "
                "for room finding all in use");

            const CacheAsks earlier{ .mResources = { { .mName = "Node",
                                         .mAsks = 100,
                                         .mHits = 70,
                                         .mLoaded = 30,
                                         .mReloaded = 10,
                                         .mCoalesced = 1,
                                         .mExpired = 3 } },
                .mNavigatorAsks = 50,
                .mNavigatorHits = 40,
                .mNavigatorStoreReads = 5,
                .mNavigatorStoreWrites = 5,
                .mStarvedLooks = 2 };
            EXPECT_EQ(caches.mAsked.since(earlier),
                (CacheAsks{ .mResources = { { .mName = "Node",
                                                .mAsks = 20,
                                                .mHits = 10,
                                                .mLoaded = 10,
                                                .mReloaded = 2,
                                                .mCoalesced = 2,
                                                .mExpired = 1 },
                                { .mName = "Image", .mAsks = 7, .mHits = 0, .mLoaded = 7 } },
                    .mNavigatorAsks = 40,
                    .mNavigatorHits = 30,
                    .mNavigatorStoreReads = 10,
                    .mNavigatorStoreWrites = 0,
                    .mStarvedLooks = 0 }));
        }
    }
}
