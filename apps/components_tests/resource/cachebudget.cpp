#include <cstdint>
#include <deque>
#include <optional>
#include <utility>

#include <gtest/gtest.h>

#include <components/resource/cachebudget.hpp>

namespace Resource
{
    namespace
    {
        /// **The budget is what the caches hold, what the system leaves beside them and what the heap holds free, less
        /// 1 GiB**: 8 GiB left and none held is 7 GiB; 8 left and 2 held, 9; and 3 the heap holds free beside them,
        /// 12; half a GiB left and 3 held, 2.5, under what they hold, so they make room; under the reserve
        /// altogether, none; where the system states nothing, a budget nothing passes.
        TEST(ResourceCacheBudgetTest, theBudgetIsWhatTheCachesHoldAndWhatTheSystemLeavesLessTheReserve)
        {
            constexpr std::uint64_t gib = std::uint64_t{ 1 } << 30;
            EXPECT_EQ(CacheBudget::derive(8 * gib, 0, 0), 7 * gib);
            EXPECT_EQ(CacheBudget::derive(8 * gib, 2 * gib, 0), 9 * gib);
            EXPECT_EQ(CacheBudget::derive(8 * gib, 2 * gib, 3 * gib), 12 * gib)
                << "the heap's free memory, the process's";
            EXPECT_EQ(CacheBudget::derive(gib / 2, 3 * gib, 0), 5 * gib / 2);
            EXPECT_EQ(CacheBudget::derive(gib / 4, gib / 2, 0), 0);
            EXPECT_EQ(CacheBudget::derive(std::nullopt, 2 * gib, 3 * gib), CacheBudget::sUnbounded);
        }

        /// A cache of entries of ten bytes, each a stamp, the oldest first; it counts how often it is asked.
        class CountedCache final : public BudgetedCache
        {
        public:
            explicit CountedCache(CacheBudget& budget, const EvictionTurn turn = EvictionTurn::ByUse)
                : mBudget(budget)
            {
                mBudget.join(*this, turn);
            }

            CountedCache(const CountedCache&) = delete;
            CountedCache& operator=(const CountedCache&) = delete;

            ~CountedCache()
            {
                mBudget.leave(*this);
                mBudget.remove(10 * (mUnheld.size() + mHeld));
            }

            void addUnheld()
            {
                mUnheld.push_back(mBudget.stamp());
                mBudget.add(10);
            }

            void addHeld()
            {
                ++mHeld;
                mBudget.add(10);
            }

            std::optional<std::uint64_t> oldestUnheld() override
            {
                ++mAsked;
                return mUnheld.empty() ? std::nullopt : std::optional(mUnheld.front());
            }

            bool evictOldest(const std::uint64_t used) override
            {
                if (mUnheld.empty() || mUnheld.front() != used)
                    return false;
                mUnheld.pop_front();
                mBudget.remove(10);
                mEvicted += 10;
                return true;
            }

            std::uint64_t destroyEvicted() override { return std::exchange(mEvicted, 0); }

            std::deque<std::uint64_t> mUnheld;
            std::uint64_t mHeld = 0;
            std::uint64_t mEvicted = 0;
            std::uint32_t mAsked = 0;

        private:
            CacheBudget& mBudget;
        };

        /// **A cache that yields first is emptied of what nothing holds before any other lets go**: a cache by use
        /// holds stamps 1, 2 and 6 and one that yields first 3, 4 and 5, sixty bytes. Under a budget of forty the
        /// yielding cache's two oldest go, though both of the other's are older; under twenty its last and then the
        /// other's oldest; and with an entry it holds beside them, thirty bytes under twenty, the entry stays and the
        /// other cache lets its oldest go.
        TEST(ResourceCacheBudgetTest, aCacheThatYieldsFirstIsEmptiedBeforeTheOthers)
        {
            CacheBudget budget(CacheBudget::sUnbounded);
            CountedCache byUse(budget, EvictionTurn::ByUse);
            CountedCache first(budget, EvictionTurn::First);
            byUse.addUnheld();
            byUse.addUnheld();
            for (std::uint32_t at = 0; at < 3; ++at)
                first.addUnheld();
            byUse.addUnheld();
            ASSERT_EQ(byUse.mUnheld, (std::deque<std::uint64_t>{ 1, 2, 6 }));
            ASSERT_EQ(first.mUnheld, (std::deque<std::uint64_t>{ 3, 4, 5 }));

            budget.setBytes(40);
            EXPECT_EQ(byUse.mUnheld, (std::deque<std::uint64_t>{ 1, 2, 6 }));
            EXPECT_EQ(first.mUnheld, (std::deque<std::uint64_t>{ 5 }));

            budget.setBytes(20);
            EXPECT_EQ(byUse.mUnheld, (std::deque<std::uint64_t>{ 2, 6 }));
            EXPECT_TRUE(first.mUnheld.empty());

            first.addHeld();
            budget.makeRoom();
            EXPECT_EQ(byUse.mUnheld, (std::deque<std::uint64_t>{ 6 }));
            EXPECT_EQ(budget.getHeld(), 20u);
        }

        /// **A look asks each cache once, and again only the one it evicted from; a cache of nothing but held entries
        /// is asked once a tick**: two caches of three unheld entries and one of five held, 110 bytes under a budget
        /// of 70. The deriving worker's look evicts the four oldest, in the order of their stamps across both caches:
        /// each cache asked as the look starts, and the one evicted from after each eviction, two asks more apiece,
        /// where every eviction asked all three. The held cache was asked once, and is not asked by the insertions
        /// that follow, each of which evicts what it added, until the worker's next look.
        TEST(ResourceCacheBudgetTest, aLookAsksAgainOnlyTheCacheItEvictedFrom)
        {
            CacheBudget budget(CacheBudget::sUnbounded);
            CountedCache first(budget);
            CountedCache second(budget);
            CountedCache held(budget);
            for (std::uint32_t at = 0; at < 3; ++at)
            {
                first.addUnheld();
                second.addUnheld();
            }
            for (std::uint32_t at = 0; at < 5; ++at)
                held.addHeld();
            ASSERT_EQ(budget.getHeld(), 110u);

            budget.setBytes(70);
            EXPECT_EQ(budget.getHeld(), 70u);
            EXPECT_EQ(first.mUnheld.size(), 1u);
            EXPECT_EQ(second.mUnheld.size(), 1u);
            EXPECT_EQ(first.mAsked, 3u);
            EXPECT_EQ(second.mAsked, 3u);
            EXPECT_EQ(held.mAsked, 1u);

            first.addUnheld();
            budget.makeRoomForInsertion(10);
            second.addUnheld();
            budget.makeRoomForInsertion(10);
            EXPECT_EQ(budget.getHeld(), 70u);
            EXPECT_EQ(first.mAsked + second.mAsked, 6u + 2 * 3)
                << "each look asks both, and the one it took from again";
            EXPECT_EQ(held.mAsked, 1u) << "all held: not asked again before the worker's look";

            budget.makeRoom();
            EXPECT_EQ(held.mAsked, 1u) << "within the budget, no look";
            budget.setBytes(60);
            EXPECT_EQ(held.mAsked, 2u) << "asked again by the worker's look";
            EXPECT_EQ(budget.getHeld(), 60u);
        }

        /// **What the caches destroyed and took in is answered once**: 110 taken in, and the 40 the worker's look
        /// evicted, destroyed by the worker that looked; a second ask finds neither; and an entry its remover
        /// dropped is counted where it says so.
        TEST(ResourceCacheBudgetTest, theCachesFlowsAreAnsweredOnce)
        {
            CacheBudget budget(CacheBudget::sUnbounded);
            CountedCache cache(budget);
            for (std::uint32_t at = 0; at < 11; ++at)
                cache.addUnheld();
            budget.setBytes(70);
            const CacheFlows flows = budget.takeFlows();
            EXPECT_EQ(flows.mInsertedBytes, 110u);
            EXPECT_EQ(flows.mDestroyedBytes, 40u);
            const CacheFlows none = budget.takeFlows();
            EXPECT_EQ(none.mInsertedBytes, 0u);
            EXPECT_EQ(none.mDestroyedBytes, 0u);
            budget.noteDestroyed(7);
            EXPECT_EQ(budget.takeFlows().mDestroyedBytes, 7u);
        }

        /// **The budget is derived at each ask from what the system derives, the device's claim and the limit**: 10
        /// derived less a claim of 3 is 7, held to a limit of 5 is 5; the limit let go, 7; the claim gone, 10.
        TEST(ResourceCacheBudgetTest, theBudgetIsTheDerivedLessTheClaimHeldToTheLimit)
        {
            CacheBudget budget(10);
            budget.yieldTo(3);
            EXPECT_EQ(budget.getBytes(), 7u);
            budget.limit(5);
            EXPECT_EQ(budget.getBytes(), 5u);
            budget.limit(std::nullopt);
            EXPECT_EQ(budget.getBytes(), 7u);
            budget.yieldTo(0);
            EXPECT_EQ(budget.getBytes(), 10u);
            budget.yieldTo(30);
            EXPECT_EQ(budget.getBytes(), 0u) << "a claim past what the system derives leaves nothing";
        }
    }
}
