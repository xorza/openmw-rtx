#include <chrono>
#include <cstdint>

#include <gtest/gtest.h>

#include <apps/openmw/mwrender/rtx/frame/standwait.hpp>
#include <components/rtx/common/jobprogress.hpp>
#include <components/rtx/renderer/crossinghold.hpp>
#include <components/rtx/renderer/worldlack.hpp>

namespace MWRender
{
    namespace
    {
        using Next = StandWait::Next;

        std::chrono::steady_clock::time_point at(const double seconds)
        {
            return std::chrono::steady_clock::time_point()
                + std::chrono::duration_cast<std::chrono::steady_clock::duration>(
                    std::chrono::duration<double>(seconds));
        }

        /// A cover that left `cells` cells and `asked` textures of the tier waited on, and `nearCells` by the near
        /// rule.
        StandWait::Covered left(const std::uint32_t cells, const std::uint32_t asked, const std::uint32_t nearCells)
        {
            return StandWait::Covered{
                .mLack = { .mCellsToStand = cells, .mMissing = { .mAsked = asked } },
                .mNearLack = { .mCellsToStand = nearCells },
            };
        }

        void expectProgress(const StandWait& wait, const std::uint32_t made, const std::uint32_t count)
        {
            const Rtx::JobProgress progress = wait.getProgress();
            EXPECT_EQ(progress.mMade, made);
            EXPECT_EQ(progress.mCount, count);
        }

        /// **A wait counts what is left, says when a cover came no nearer, and gives up once its patience has
        /// passed since the count last fell.** Three cells and two textures are 5 left. Covers at 1 s leave 3, a
        /// fall: cover again, 2 of 5 made. At 2 s still 3, and at 3 s 4: neither came nearer than the cover
        /// before, so the reader's next cell is waited for. At 4 s, 3 again: nearer than the 4 before, yet no
        /// lower than the least, so the patience still runs from 1 s. Ten seconds of it end at 11 s: a cover at
        /// 11 s exactly is inside it, and one a millisecond later gives up, done.
        TEST(RtxStandWaitTest, aWaitGivesUpOnceItsPatiencePassedSinceTheCountLastFell)
        {
            StandWait wait(std::chrono::seconds(10));
            ASSERT_TRUE(wait.begin(left(3, 2, 1), at(0.0)));
            expectProgress(wait, 0, 5);

            EXPECT_EQ(wait.covered(left(2, 1, 1), at(1.0)), Next::CoverAgain);
            expectProgress(wait, 2, 5);
            EXPECT_EQ(wait.covered(left(2, 1, 1), at(2.0)), Next::AwaitCell);
            EXPECT_EQ(wait.covered(left(3, 1, 1), at(3.0)), Next::AwaitCell);
            expectProgress(wait, 1, 5);
            EXPECT_EQ(wait.covered(left(2, 1, 1), at(4.0)), Next::CoverAgain);
            EXPECT_EQ(wait.covered(left(2, 1, 1), at(11.0)), Next::AwaitCell) << "ten seconds since the fall at 1 s";
            expectProgress(wait, 2, 5);
            EXPECT_EQ(wait.covered(left(2, 1, 1), at(11.001)), Next::GaveUp);
            expectProgress(wait, 5, 5);
            EXPECT_TRUE(wait.getProgress().isDone());

            // A fall moves the patience on: from 9 s, a cover at 18 s is inside it.
            StandWait falling(std::chrono::seconds(10));
            ASSERT_TRUE(falling.begin(left(4, 0, 0), at(0.0)));
            EXPECT_EQ(falling.covered(left(2, 0, 0), at(9.0)), Next::CoverAgain);
            EXPECT_EQ(falling.covered(left(2, 0, 0), at(18.0)), Next::AwaitCell);
            EXPECT_EQ(falling.covered(left(0, 0, 0), at(30.0)), Next::Whole) << "whole however late";
            expectProgress(falling, 4, 4);
        }

        /// **Whole is `WorldLack`'s own statement of it**: nothing lacking and no hand-over arriving. A first cover
        /// that stands whole waits for nothing; one that lacks nothing with its hand-over still arriving is one
        /// thing left, and stays one however often it is covered; and a count past the first cover's, more cells
        /// asked than at the start, is no progress below nought.
        TEST(RtxStandWaitTest, wholeIsNothingLackingAndNothingArriving)
        {
            StandWait whole(std::chrono::seconds(10));
            EXPECT_FALSE(whole.begin(left(0, 0, 0), at(0.0)));
            expectProgress(whole, 0, 0);
            EXPECT_TRUE(whole.getProgress().isDone());

            StandWait::Covered arriving = left(0, 0, 0);
            arriving.mLack.mArriving = true;
            StandWait wait(std::chrono::seconds(10));
            ASSERT_TRUE(wait.begin(arriving, at(0.0)));
            expectProgress(wait, 0, 1);
            EXPECT_EQ(wait.covered(arriving, at(0.5)), Next::AwaitCell);
            EXPECT_EQ(wait.covered(left(7, 0, 0), at(1.0)), Next::AwaitCell);
            expectProgress(wait, 0, 1);
            EXPECT_EQ(wait.covered(left(0, 0, 0), at(1.5)), Next::Whole);
            expectProgress(wait, 1, 1);
        }

        /// **A hold reports how long it was, how much of it the near rule had, its covers and what the first cover
        /// lacked.** The near rule stands at the cover at 0.25 s with the rest still to come, so 250 ms of a
        /// 2000 ms hold are a player's; one that stood by it at the first cover has none, and one that stands by it
        /// only as the whole does was held by it throughout.
        TEST(RtxStandWaitTest, aHoldReportsItsLengthItsNearPartAndWhatItLacked)
        {
            StandWait wait(std::chrono::seconds(10));
            const StandWait::Covered first = left(6, 3, 2);
            ASSERT_TRUE(wait.begin(first, at(10.0)));
            EXPECT_EQ(wait.covered(left(4, 0, 0), at(10.25)), Next::CoverAgain);
            EXPECT_EQ(wait.covered(left(1, 0, 0), at(11.0)), Next::CoverAgain);
            EXPECT_EQ(wait.covered(left(0, 0, 0), at(11.5)), Next::Whole);
            const Rtx::CrossingHold hold = wait.getHold(at(12.0));
            EXPECT_EQ(hold.mMs, 2000.0);
            EXPECT_EQ(hold.mNearMs, 250.0);
            EXPECT_EQ(hold.mCovers, 4u);
            EXPECT_EQ(hold.mLacked, first.mLack);
            EXPECT_EQ(hold.mNearLacked, first.mNearLack);

            StandWait stoodNear(std::chrono::seconds(10));
            ASSERT_TRUE(stoodNear.begin(left(5, 0, 0), at(0.0)));
            EXPECT_EQ(stoodNear.getHold(at(1.0)).mNearMs, 0.0);
            EXPECT_EQ(stoodNear.getHold(at(1.0)).mCovers, 1u);

            StandWait together(std::chrono::seconds(10));
            ASSERT_TRUE(together.begin(left(5, 0, 5), at(0.0)));
            EXPECT_EQ(together.covered(left(0, 0, 0), at(0.5)), Next::Whole);
            EXPECT_EQ(together.getHold(at(0.75)).mNearMs, 750.0) << "what stands with the rest was held for all of it";
        }
    }
}
