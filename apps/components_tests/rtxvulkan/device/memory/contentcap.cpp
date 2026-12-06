#include <gtest/gtest.h>

#include <components/rtxvulkan/device/memory/contentcap.hpp>

namespace Rtx
{
    namespace
    {
        /// A heap of 8,000 the process holds 3,000 of, 200 of that let go: 2,800 held, of which the arena's blocks are
        /// 1,000, so 1,800 stand outside it. The frame holds 500 of a reserve of 800, a gap of 300, and one table
        /// owes a growth of 100: 400 owed outside. With a chunk of 64 for what moves, 1,800 + 400 + 64 = 2,264 are
        /// spoken for and the cap is 8,000 - 2,264 = 5,736.
        constexpr CapTerms sTerms{
            .mBudgetBytes = 8000,
            .mUsedBytes = 3000,
            .mLetGoBytes = 200,
            .mContentBytes = 1000,
            .mFrameHeldBytes = 500,
            .mFrameReserveBytes = 800,
            .mLargestOwedBytes = 100,
            .mTransitBytes = 64,
        };

        /// `sTerms` with one term changed.
        constexpr CapTerms with(VkDeviceSize CapTerms::* const term, const VkDeviceSize value)
        {
            CapTerms changed = sTerms;
            changed.*term = value;
            return changed;
        }

        /// **The arena's cap is the budget less what stands outside the arena, what that owes and the chunk kept
        /// for what moves, and every term moves it by its own amount.**
        TEST(RtxContentCapTest, theCapIsTheBudgetLessWhatIsSpokenForAndEveryTermMovesIt)
        {
            EXPECT_EQ(contentCapOf(sTerms), 5736u);
            EXPECT_EQ(owedOutsideOf(sTerms), 400u);

            EXPECT_EQ(contentCapOf(with(&CapTerms::mBudgetBytes, 9000)), 6736u);
            EXPECT_EQ(contentCapOf(with(&CapTerms::mUsedBytes, 3500)), 5236u) << "500 more held outside";
            EXPECT_EQ(contentCapOf(with(&CapTerms::mLetGoBytes, 0)), 5536u) << "what was let go counted as held";
            EXPECT_EQ(contentCapOf(with(&CapTerms::mContentBytes, 2000)), 6736u) << "1,000 of the held is the arena's";
            EXPECT_EQ(contentCapOf(with(&CapTerms::mFrameReserveBytes, 1000)), 5536u) << "a gap of 500";
            EXPECT_EQ(contentCapOf(with(&CapTerms::mLargestOwedBytes, 0)), 5836u);
            EXPECT_EQ(contentCapOf(with(&CapTerms::mTransitBytes, 0)), 5800u);
        }

        /// **Nothing in it goes below nought**: a frame that holds its reserve or more owes no gap, an arena that
        /// holds more than the driver counts yet leaves nothing outside it, as does a usage wholly let go, and what
        /// is spoken for at the budget or past it leaves a cap of nought.
        TEST(RtxContentCapTest, noTermGoesBelowNought)
        {
            EXPECT_EQ(owedOutsideOf(with(&CapTerms::mFrameHeldBytes, 800)), 100u) << "the reserve met";
            EXPECT_EQ(owedOutsideOf(with(&CapTerms::mFrameHeldBytes, 900)), 100u) << "the reserve passed";
            EXPECT_EQ(contentCapOf(with(&CapTerms::mFrameHeldBytes, 900)), 6036u);

            EXPECT_EQ(contentCapOf(with(&CapTerms::mContentBytes, 3000)), 7536u)
                << "a block made after the driver's usage was read: 8,000 - 400 - 64";
            EXPECT_EQ(contentCapOf(with(&CapTerms::mLetGoBytes, 4000)), 7536u) << "more let go than is counted";

            EXPECT_EQ(contentCapOf(with(&CapTerms::mBudgetBytes, 2264)), 0u) << "spoken for to the byte";
            EXPECT_EQ(contentCapOf(with(&CapTerms::mBudgetBytes, 2265)), 1u);
            EXPECT_EQ(contentCapOf(with(&CapTerms::mBudgetBytes, 2000)), 0u) << "spoken for past the budget";
            EXPECT_EQ(contentCapOf(CapTerms{}), 0u);
        }
    }
}
