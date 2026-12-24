#include <span>
#include <string>

#include <gtest/gtest.h>

#include <apps/rtxtool/model/placefigures.hpp>
#include <apps/rtxtool/model/placereport.hpp>
#include <components/rtx/renderer/framespend.hpp>

namespace RtxTool
{
    namespace
    {
        /// A crossing is the frame that dropped, whole: the count, how many rebuilt, the worst and
        /// the total are what the report reads, and nothing else is measured.
        TEST(RtxPlaceFiguresTest, crossingsCountTheFramesThatDropped)
        {
            Crossings crossings;
            crossings.add(false, 40.0);
            crossings.add(true, 250.0);
            crossings.add(false, 10.0);

            EXPECT_EQ(crossings.mCount, 3u);
            EXPECT_EQ(crossings.mRebuilds, 1u);
            EXPECT_EQ(crossings.mWorstMs, 250.0);
            EXPECT_EQ(crossings.mTotalMs, 300.0);
        }

        /// A run held where every frame's loop read the time asked at the least: the shortest reading is the one that
        /// says, and a frame that left none did not hold.
        TEST(RtxPlaceFiguresTest, aRunHeldWhereEveryFramesLoopReadTheTimeAsked)
        {
            HoldTimes hold;
            EXPECT_FALSE(hold.heldEvery(8.0, 0)) << "a run of no frame held nothing";
            EXPECT_FALSE(hold.heldEvery(8.0, 1)) << "a frame that left no reading";

            hold.add(8.00009);
            hold.add(8.0);
            hold.add(8.00006);
            EXPECT_EQ(hold.mShortestMs, 8.0);
            EXPECT_EQ(hold.mLongestMs, 8.00009);
            EXPECT_EQ(hold.mFrames, 3u);
            EXPECT_TRUE(hold.heldEvery(8.0, 3));
            EXPECT_FALSE(hold.heldEvery(8.0, 4)) << "three readings of four frames";
            EXPECT_FALSE(hold.heldEvery(8.00001, 3)) << "the shortest frame read under the time";

            hold.add(7.99999);
            EXPECT_FALSE(hold.heldEvery(8.0, 4)) << "one frame a tick short fails the run";
        }

        /// The arrivals count the frames that extended the scene and keep the three worst frames of
        /// the run whatever they carried, longest first, so a reader can say whose the tail is.
        TEST(RtxPlaceFiguresTest, arrivalsCountExtendingFramesAndKeepTheThreeWorst)
        {
            Arrivals arrivals;
            Rtx::FrameSpend spend;
            spend.at(Rtx::Timing::Place) = 2.0;
            spend.at(Rtx::Timing::Upload) = 1.9;
            spend.at(Rtx::Timing::Finish) = 1.5;
            spend.at(Rtx::Timing::Wait) = 1.4;
            spend.at(Rtx::Timing::Walk) = 0.5;
            // The limiter's sleep is the largest figure of the frame and a share of `update`, so it
            // is not among the stretches printed.
            spend.at(Rtx::Timing::Update) = 4.0;
            spend.at(Rtx::Timing::Sleep) = 3.5;

            const auto frameOf = [&](const double frameMs) {
                Rtx::FrameSpend frame = spend;
                frame.at(Rtx::Timing::Frame) = frameMs;
                return frame;
            };
            arrivals.add(0, frameOf(5.0));
            arrivals.add(12, frameOf(9.0));
            arrivals.add(0, frameOf(4.0));
            arrivals.add(3, frameOf(7.0));
            arrivals.add(0, frameOf(6.0));

            EXPECT_EQ(arrivals.mFrames, 2u);
            EXPECT_EQ(arrivals.mMeshes, 15u);
            EXPECT_EQ(arrivals.mWorstMs, 9.0);
            EXPECT_EQ(arrivals.getMeanMs(), 8.0) << "(9 + 7) / 2";

            const std::span<const WorstFrame> worst = arrivals.mWorst.get();
            ASSERT_EQ(worst.size(), 3u);
            EXPECT_EQ(worst[0].getFrameMs(), 9.0);
            EXPECT_EQ(worst[0].mArrivedMeshes, 12u);
            EXPECT_EQ(worst[1].getFrameMs(), 7.0);
            EXPECT_EQ(worst[2].getFrameMs(), 6.0);
            EXPECT_EQ(worst[2].mArrivedMeshes, 0u);

            BenchPlace place;
            place.mView = "still";
            place.mFrames = 5;
            place.mWallSeconds = 1.0;
            place.mArrivals = arrivals;
            const std::string described = describePlace(place, FrameUse::Timed);
            EXPECT_NE(described.find("2 frames extended the scene with 15 meshes"), std::string::npos) << described;
            // The three largest stretches, and never a share beside its whole: `upload` is most of
            // `place`, `wait` most of `finish` and `sleep` most of `update`, so `update` leads and
            // `finish` is the third.
            EXPECT_NE(described.find("9.0 ms (12 meshes: update 4.0 place 2.0 finish 1.5)"), std::string::npos)
                << described;
        }
    }
}
