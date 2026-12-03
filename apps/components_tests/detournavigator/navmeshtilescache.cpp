#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <random>
#include <utility>

#include <gtest/gtest.h>

#include <osg/Vec3f>

#include <components/contentstore/key.hpp>
#include <components/detournavigator/navmeshtilescache.hpp>
#include <components/detournavigator/preparednavmeshdata.hpp>
#include <components/detournavigator/recast.hpp>
#include <components/detournavigator/stats.hpp>
#include <components/resource/cachebudget.hpp>

#include "generate.hpp"

namespace
{
    using namespace testing;
    using namespace DetourNavigator;
    using namespace DetourNavigator::Tests;

    template <class T, class Random>
    void generateRecastArray(T*& values, std::size_t size, Random& random)
    {
        values = static_cast<T*>(permRecastAlloc(size * sizeof(T)));
        generateRange(values, values + static_cast<std::ptrdiff_t>(size), random);
    }

    template <class Random>
    void generate(rcPolyMesh& value, std::int32_t size, Random& random)
    {
        value.nverts = size;
        value.maxpolys = size;
        value.nvp = size;
        value.npolys = size;
        rcVcopy(value.bmin, osg::Vec3f(-1, -2, -3).ptr());
        rcVcopy(value.bmax, osg::Vec3f(3, 2, 1).ptr());
        generateValue(value.cs, random);
        generateValue(value.ch, random);
        generateValue(value.borderSize, random);
        generateValue(value.maxEdgeError, random);
        generateRecastArray(value.verts, getVertsLength(value), random);
        generateRecastArray(value.polys, getPolysLength(value), random);
        generateRecastArray(value.regs, getRegsLength(value), random);
        generateRecastArray(value.flags, getFlagsLength(value), random);
        generateRecastArray(value.areas, getAreasLength(value), random);
    }

    template <class Random>
    void generate(rcPolyMeshDetail& value, std::int32_t size, Random& random)
    {
        value.nmeshes = size;
        value.nverts = size;
        value.ntris = size;
        generateRecastArray(value.meshes, getMeshesLength(value), random);
        generateRecastArray(value.verts, getVertsLength(value), random);
        generateRecastArray(value.tris, getTrisLength(value), random);
    }

    template <class Random>
    void generate(PreparedNavMeshData& value, std::int32_t size, Random& random)
    {
        generateValue(value.mUserId, random);
        generateValue(value.mCellHeight, random);
        generateValue(value.mCellSize, random);
        generate(value.mPolyMesh, size, random);
        generate(value.mPolyMeshDetail, size, random);
    }

    /// A tile of `size`, its values those `seed` draws: two seeds make two tiles of one size.
    std::unique_ptr<PreparedNavMeshData> makePeparedNavMeshData(std::int32_t size, std::uint32_t seed)
    {
        std::minstd_rand random(seed);
        auto result = std::make_unique<PreparedNavMeshData>();
        generate(*result, size, random);
        return result;
    }

    std::unique_ptr<PreparedNavMeshData> clone(const PreparedNavMeshData& value)
    {
        return std::make_unique<PreparedNavMeshData>(value);
    }

    /// One entry nothing holds in a cache that goes by its use, as a model's does: stamped as it is made.
    class ModelCache final : public Resource::BudgetedCache
    {
    public:
        ModelCache(Resource::CacheBudget& budget, const std::uint64_t bytes)
            : mBudget(budget)
            , mBytes(bytes)
            , mUsed(budget.stamp())
        {
            mBudget.join(*this, Resource::EvictionTurn::ByUse);
            mBudget.add(mBytes);
        }

        ~ModelCache()
        {
            mBudget.leave(*this);
            if (mKept)
                mBudget.remove(mBytes);
        }

        std::optional<std::uint64_t> oldestUnheld() override { return mKept ? std::optional(mUsed) : std::nullopt; }

        bool evictOldest(const std::uint64_t used) override
        {
            if (!mKept || used != mUsed)
                return false;
            mKept = false;
            mBudget.remove(mBytes);
            return true;
        }

        std::uint64_t destroyEvicted() override { return 0; }

        bool isKept() const { return mKept; }

    private:
        Resource::CacheBudget& mBudget;
        std::uint64_t mBytes;
        std::uint64_t mUsed;
        bool mKept = true;
    };

    struct DetourNavigatorNavMeshTilesCacheTest : Test
    {
        const ContentStore::Key mKey{ { 1, 2 } };
        const ContentStore::Key mAnotherKey{ { 1, 3 } };
        const ContentStore::Key mThirdKey{ { 4, 2 } };
        std::unique_ptr<PreparedNavMeshData> mPreparedNavMeshData{ makePeparedNavMeshData(3, 1) };

        const std::size_t mItemSize
            = sizeof(NavMeshTilesCache::Item) + sizeof(*mPreparedNavMeshData) + getSize(*mPreparedNavMeshData);
    };

    TEST_F(DetourNavigatorNavMeshTilesCacheTest, get_for_empty_cache_should_return_empty_value)
    {
        Resource::CacheBudget budget(0);
        NavMeshTilesCache cache(budget);

        EXPECT_FALSE(cache.get(mKey));
    }

    /// Past the budget, a tile is handed over and kept while it is used: the budget stands past its bytes until it is
    /// let go of, and the next insertion lets it go. What the cache held leaves the budget with it. **A tile is its
    /// key and its mesh**, and nothing of what it was made from.
    TEST_F(DetourNavigatorNavMeshTilesCacheTest, set_past_the_budget_hands_the_tile_over_and_keeps_it_while_used)
    {
        Resource::CacheBudget budget(0);
        {
            NavMeshTilesCache cache(budget);
            {
                const auto result = cache.set(mKey, std::move(mPreparedNavMeshData));
                EXPECT_TRUE(result);
                EXPECT_EQ(budget.getHeld(), mItemSize);
                EXPECT_EQ(cache.getStats().mNavMeshCacheSize, mItemSize);
            }
            EXPECT_TRUE(cache.get(mKey)) << "let go of, and nothing asked room";
        }
        EXPECT_EQ(budget.getHeld(), 0u) << "the cache's tiles left the budget with it";
    }

    TEST_F(DetourNavigatorNavMeshTilesCacheTest, set_should_return_cached_value)
    {
        Resource::CacheBudget budget(mItemSize);
        NavMeshTilesCache cache(budget);
        const auto copy = clone(*mPreparedNavMeshData);
        ASSERT_EQ(*mPreparedNavMeshData, *copy);

        const auto result = cache.set(mKey, std::move(mPreparedNavMeshData));
        ASSERT_TRUE(result);
        EXPECT_EQ(result.get(), *copy);
    }

    /// A second tile under a key the cache holds is dropped for the first, and counts as an ask it answered.
    TEST_F(DetourNavigatorNavMeshTilesCacheTest, set_existing_element_should_return_cached_element)
    {
        Resource::CacheBudget budget(2 * mItemSize);
        NavMeshTilesCache cache(budget);
        const auto first = clone(*mPreparedNavMeshData);

        cache.set(mKey, std::move(mPreparedNavMeshData));
        EXPECT_EQ(mPreparedNavMeshData, nullptr);
        const auto result = cache.set(mKey, makePeparedNavMeshData(3, 2));
        ASSERT_TRUE(result);
        EXPECT_EQ(result.get(), *first);
        EXPECT_EQ(budget.getHeld(), mItemSize);

        const NavMeshTilesCacheStats stats = cache.getStats();
        EXPECT_EQ(stats.mGetCount, 1u);
        EXPECT_EQ(stats.mHitCount, 1u);
        EXPECT_EQ(stats.mUsedNavMeshTiles, 1u);
        EXPECT_EQ(stats.mCachedNavMeshTiles, 0u);
    }

    TEST_F(DetourNavigatorNavMeshTilesCacheTest, get_should_return_cached_value)
    {
        Resource::CacheBudget budget(mItemSize);
        NavMeshTilesCache cache(budget);
        const auto copy = clone(*mPreparedNavMeshData);

        cache.set(mKey, std::move(mPreparedNavMeshData));
        const auto result = cache.get(mKey);
        ASSERT_TRUE(result);
        EXPECT_EQ(result.get(), *copy);
    }

    /// Each word of the key tells two tiles apart.
    TEST_F(DetourNavigatorNavMeshTilesCacheTest, get_for_another_key_should_return_empty_value)
    {
        Resource::CacheBudget budget(mItemSize);
        NavMeshTilesCache cache(budget);

        cache.set(mKey, std::move(mPreparedNavMeshData));
        EXPECT_FALSE(cache.get(mAnotherKey)) << "the second word differs";
        EXPECT_FALSE(cache.get(mThirdKey)) << "the first word differs";

        const NavMeshTilesCacheStats stats = cache.getStats();
        EXPECT_EQ(stats.mGetCount, 2u);
        EXPECT_EQ(stats.mHitCount, 0u);
        EXPECT_EQ(stats.mUsedNavMeshTiles, 0u);
        EXPECT_EQ(stats.mCachedNavMeshTiles, 1u);
    }

    TEST_F(DetourNavigatorNavMeshTilesCacheTest, set_should_replace_unused_value)
    {
        Resource::CacheBudget budget(mItemSize);
        NavMeshTilesCache cache(budget);

        auto anotherPreparedNavMeshData = makePeparedNavMeshData(3, 2);
        const auto copy = clone(*anotherPreparedNavMeshData);
        ASSERT_NE(*copy, *mPreparedNavMeshData);

        cache.set(mKey, std::move(mPreparedNavMeshData));
        const auto result = cache.set(mAnotherKey, std::move(anotherPreparedNavMeshData));
        ASSERT_TRUE(result);
        EXPECT_EQ(result.get(), *copy);
        EXPECT_FALSE(cache.get(mKey));
    }

    /// A tile in use is never let go of: a second past the budget stands beside it, the budget past its bytes.
    TEST_F(DetourNavigatorNavMeshTilesCacheTest, set_should_not_replace_used_value)
    {
        Resource::CacheBudget budget(mItemSize);
        NavMeshTilesCache cache(budget);

        const auto value = cache.set(mKey, std::move(mPreparedNavMeshData));
        EXPECT_TRUE(cache.set(mAnotherKey, makePeparedNavMeshData(3, 2)));
        EXPECT_TRUE(cache.get(mKey));
        EXPECT_EQ(budget.getHeld(), 2 * mItemSize);
        EXPECT_EQ(budget.getBytes(), mItemSize);
    }

    TEST_F(DetourNavigatorNavMeshTilesCacheTest, set_should_replace_unused_least_recently_set_value)
    {
        Resource::CacheBudget budget(2 * mItemSize);
        NavMeshTilesCache cache(budget);
        const auto copy = clone(*mPreparedNavMeshData);

        ASSERT_TRUE(cache.set(mAnotherKey, makePeparedNavMeshData(3, 2))) << "the least recently set";
        ASSERT_TRUE(cache.set(mThirdKey, makePeparedNavMeshData(3, 3))) << "the most recently set";

        const auto result = cache.set(mKey, std::move(mPreparedNavMeshData));
        EXPECT_EQ(result.get(), *copy);

        EXPECT_FALSE(cache.get(mAnotherKey));
        EXPECT_TRUE(cache.get(mThirdKey));
    }

    TEST_F(DetourNavigatorNavMeshTilesCacheTest, set_should_replace_unused_least_recently_used_value)
    {
        Resource::CacheBudget budget(2 * mItemSize);
        NavMeshTilesCache cache(budget);

        auto leastRecentlyUsedData = makePeparedNavMeshData(3, 2);
        const auto leastRecentlyUsedCopy = clone(*leastRecentlyUsedData);

        auto mostRecentlyUsedData = makePeparedNavMeshData(3, 3);
        const auto mostRecentlyUsedCopy = clone(*mostRecentlyUsedData);
        ASSERT_NE(*leastRecentlyUsedCopy, *mostRecentlyUsedCopy);

        cache.set(mAnotherKey, std::move(leastRecentlyUsedData));
        cache.set(mThirdKey, std::move(mostRecentlyUsedData));

        {
            const auto value = cache.get(mAnotherKey);
            ASSERT_TRUE(value);
            ASSERT_EQ(value.get(), *leastRecentlyUsedCopy);
        }

        {
            const auto value = cache.get(mThirdKey);
            ASSERT_TRUE(value);
            ASSERT_EQ(value.get(), *mostRecentlyUsedCopy);
        }

        const auto copy = clone(*mPreparedNavMeshData);
        const auto result = cache.set(mKey, std::move(mPreparedNavMeshData));
        EXPECT_EQ(result.get(), *copy);

        EXPECT_FALSE(cache.get(mAnotherKey));
        EXPECT_TRUE(cache.get(mThirdKey));
    }

    /// A tile past the whole budget is handed over all the same, and the budget lets go of every unused tile for it.
    TEST_F(DetourNavigatorNavMeshTilesCacheTest, a_tile_past_the_budget_is_handed_over_and_the_unused_tiles_go_for_it)
    {
        Resource::CacheBudget budget(2 * mItemSize);
        NavMeshTilesCache cache(budget);

        cache.set(mKey, std::move(mPreparedNavMeshData));
        EXPECT_TRUE(cache.set(mAnotherKey, makePeparedNavMeshData(10, 2)));
        EXPECT_FALSE(cache.get(mKey)) << "an unused tile kept past the budget";
    }

    /// Of the tiles the budget lets go of for one past it, the used one stays and the unused goes.
    TEST_F(DetourNavigatorNavMeshTilesCacheTest, a_tile_past_the_budget_lets_the_unused_go_and_keeps_the_used)
    {
        Resource::CacheBudget budget(2 * mItemSize);
        NavMeshTilesCache cache(budget);

        const auto value = cache.set(mKey, std::move(mPreparedNavMeshData));
        ASSERT_TRUE(value);
        ASSERT_TRUE(cache.set(mAnotherKey, makePeparedNavMeshData(3, 2)));
        EXPECT_TRUE(cache.set(mThirdKey, makePeparedNavMeshData(10, 3)));
        EXPECT_TRUE(cache.get(mKey));
        EXPECT_FALSE(cache.get(mAnotherKey));
    }

    /// **A tile nothing uses goes before another cache's entry, however much older that is**, and a tile in use
    /// does not: a model older than every tile and one unused tile fill the budget. The next tile lets the unused
    /// one go and the model stays; the one after, with every tile in use, takes the model.
    TEST_F(DetourNavigatorNavMeshTilesCacheTest, an_unused_tile_goes_before_an_older_entry_of_another_cache)
    {
        constexpr std::uint64_t modelBytes = 10;
        Resource::CacheBudget budget(mItemSize + modelBytes);
        const ModelCache model(budget, modelBytes);
        NavMeshTilesCache cache(budget);

        cache.set(mKey, std::move(mPreparedNavMeshData));
        ASSERT_EQ(budget.getHeld(), mItemSize + modelBytes);

        const auto used = cache.set(mAnotherKey, makePeparedNavMeshData(3, 2));
        EXPECT_FALSE(cache.get(mKey)) << "the unused tile";
        EXPECT_TRUE(model.isKept()) << "older than the tile, and of a cache that goes by use";
        EXPECT_EQ(budget.getHeld(), mItemSize + modelBytes);

        const auto alsoUsed = cache.set(mThirdKey, makePeparedNavMeshData(3, 3));
        EXPECT_FALSE(model.isKept()) << "every tile in use";
        EXPECT_EQ(budget.getHeld(), 2 * mItemSize);
    }

    TEST_F(DetourNavigatorNavMeshTilesCacheTest,
        release_used_after_set_then_used_by_get_item_should_left_this_item_available)
    {
        Resource::CacheBudget budget(mItemSize);
        NavMeshTilesCache cache(budget);

        const auto firstCopy = cache.set(mKey, std::move(mPreparedNavMeshData));
        ASSERT_TRUE(firstCopy);
        {
            const auto secondCopy = cache.get(mKey);
            ASSERT_TRUE(secondCopy);
        }
        EXPECT_TRUE(cache.set(mAnotherKey, makePeparedNavMeshData(3, 2)));
        EXPECT_TRUE(cache.get(mKey));
    }

    TEST_F(DetourNavigatorNavMeshTilesCacheTest, release_twice_used_item_should_left_this_item_available)
    {
        Resource::CacheBudget budget(mItemSize);
        NavMeshTilesCache cache(budget);

        cache.set(mKey, std::move(mPreparedNavMeshData));
        const auto firstCopy = cache.get(mKey);
        ASSERT_TRUE(firstCopy);
        {
            const auto secondCopy = cache.get(mKey);
            ASSERT_TRUE(secondCopy);
        }
        EXPECT_TRUE(cache.set(mAnotherKey, makePeparedNavMeshData(3, 2)));
        EXPECT_TRUE(cache.get(mKey));
    }
}
