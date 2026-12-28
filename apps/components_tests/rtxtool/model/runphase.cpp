#include <cstddef>
#include <cstdint>
#include <optional>

#include <gtest/gtest.h>

#include <apps/components_tests/rtx/support/death.hpp>
#include <apps/rtxtool/model/runphase.hpp>

namespace RtxTool
{
    namespace
    {
        /// **A run of three stops, each ending another way, stands where each step leaves it.** The first measures
        /// and is held a frame for its probe, traced with sample 7; the second is passed over before it begins,
        /// which no stop stands through; the third fails after it began, and the run is over. The stop the run
        /// is at is the one standing, then the next, then the count.
        TEST(RtxRunSequenceTest, aRunStandsWhereEachStepLeavesIt)
        {
            RunSequence run;
            EXPECT_EQ(run.getPhase(), RunPhase(AwaitingStop{ .mNext = 0 }));
            EXPECT_FALSE(run.isAdopted());
            EXPECT_EQ(run.getCount(), 0u);
            EXPECT_EQ(run.standing(), std::nullopt);

            run.adopted(3);
            EXPECT_TRUE(run.isAdopted());
            EXPECT_EQ(run.getCount(), 3u);
            EXPECT_EQ(run.getPhase(), RunPhase(AwaitingStop{ .mNext = 0 }));
            EXPECT_EQ(run.getAt(), 0u);

            run.began();
            EXPECT_EQ(run.getPhase(), RunPhase(Running{ .mStop = 0 }));
            EXPECT_EQ(run.standing(), std::optional<std::size_t>(0));
            EXPECT_EQ(run.probeSample(), std::nullopt);

            run.measured(7);
            EXPECT_EQ(run.getPhase(), RunPhase(Probing{ .mStop = 0, .mSample = 7 }));
            EXPECT_EQ(run.standing(), std::optional<std::size_t>(0)) << "a stop held for its probe still stands";
            EXPECT_EQ(run.probeSample(), std::optional<std::uint32_t>(7));
            EXPECT_EQ(run.getAt(), 0u);

            run.probed();
            EXPECT_EQ(run.getPhase(), RunPhase(AwaitingStop{ .mNext = 1, .mAfterMeasured = true }));
            EXPECT_EQ(run.standing(), std::nullopt);
            EXPECT_EQ(run.getAt(), 1u);

            run.passedOver();
            EXPECT_EQ(run.getPhase(), RunPhase(AwaitingStop{ .mNext = 2 }));

            run.began();
            run.failed();
            EXPECT_TRUE(run.isDone());
            EXPECT_EQ(run.standing(), std::nullopt);
            EXPECT_EQ(run.getAt(), 3u);
        }

        /// **A run of no stop is over as its stops are adopted, a measured stop with no probe goes straight on, and
        /// a run abandoned is over wherever it stood.**
        TEST(RtxRunSequenceTest, aRunEndsWithNoStopAfterItsLastOrAbandoned)
        {
            RunSequence none;
            none.adopted(0);
            EXPECT_TRUE(none.isDone());
            EXPECT_EQ(none.getAt(), 0u);

            RunSequence two;
            two.adopted(2);
            two.began();
            two.measured(std::nullopt);
            EXPECT_EQ(two.getPhase(), RunPhase(AwaitingStop{ .mNext = 1, .mAfterMeasured = true }));
            two.began();
            two.measured(std::nullopt);
            EXPECT_TRUE(two.isDone());

            for (const std::uint32_t steps : { 0u, 1u, 2u })
            {
                RunSequence abandoned;
                if (steps >= 1)
                    abandoned.adopted(4);
                if (steps >= 2)
                    abandoned.began();
                abandoned.abandoned();
                EXPECT_TRUE(abandoned.isDone()) << steps;
            }
        }

        /// **A stop follows a measured one only where the stop before it measured its place**, with a probe or without:
        /// not the run's first, not after one that failed or was passed over, and not while a stop stands.
        TEST(RtxRunSequenceTest, aStopFollowsAMeasuredOneOnlyWhereTheOneBeforeMeasured)
        {
            RunSequence run;
            EXPECT_FALSE(run.followsMeasured()) << "before the stops are known";
            run.adopted(6);
            EXPECT_FALSE(run.followsMeasured()) << "the run's first";
            run.began();
            EXPECT_FALSE(run.followsMeasured()) << "while one stands";
            run.measured(std::nullopt);
            EXPECT_TRUE(run.followsMeasured()) << "measured";
            run.began();
            run.failed();
            EXPECT_FALSE(run.followsMeasured()) << "failed";
            run.began();
            run.measured(7);
            EXPECT_FALSE(run.followsMeasured()) << "held for its probe";
            run.probed();
            EXPECT_TRUE(run.followsMeasured()) << "probed";
            run.passedOver();
            EXPECT_FALSE(run.followsMeasured()) << "passed over, whatever stood before it";
            run.began();
            run.measured(std::nullopt);
            EXPECT_TRUE(run.followsMeasured());
            run.abandoned();
            EXPECT_FALSE(run.followsMeasured()) << "over";
        }

        /// **A step from a phase that has none ends the process where asserts are on**: a stop begun before the
        /// stops are known, while another stands or after the last; stops adopted twice; a stop failed or measured
        /// that never began, and one passed over that did; a probe come back that none was due of.
        TEST(RtxRunSequenceTest, aStepFromAPhaseThatHasNoneDies)
        {
            using Rtx::Testing::expectAssertDies;
            expectAssertDies([] { RunSequence().began(); }, "a stop began before the run's stops were adopted");
            expectAssertDies(
                [] {
                    RunSequence run;
                    run.adopted(2);
                    run.began();
                    run.began();
                },
                "a stop began while another stood, or after the run's last");
            expectAssertDies(
                [] {
                    RunSequence run;
                    run.adopted(1);
                    run.adopted(1);
                },
                "a run's stops adopted twice");
            expectAssertDies(
                [] {
                    RunSequence run;
                    run.adopted(1);
                    run.failed();
                },
                "a stop failed that was not running");
            expectAssertDies(
                [] {
                    RunSequence run;
                    run.adopted(1);
                    run.measured(std::nullopt);
                },
                "a stop measured that was not running");
            expectAssertDies(
                [] {
                    RunSequence run;
                    run.adopted(1);
                    run.began();
                    run.passedOver();
                },
                "a stop passed over that began, or after the run's last");
            expectAssertDies(
                [] {
                    RunSequence run;
                    run.adopted(1);
                    run.began();
                    run.probed();
                },
                "a probe came back that none was due of");
        }
    }
}
