#include <chrono>
#include <optional>

#include <gtest/gtest.h>

#include <apps/openmw/mwrender/framesaside.hpp>
#include <apps/openmw/mwrender/rtx/frame/frameledger.hpp>
#include <apps/openmw/mwrender/rtx/frame/sessiontimes.hpp>
#include <components/rtx/renderer/framespend.hpp>
#include <components/rtx/renderer/frametimehistogram.hpp>

namespace MWRender
{
    namespace
    {
        using std::chrono::milliseconds;

        /// Runs `times` through a frame every `gap`, `count` of them, from `at` on.
        void run(SessionTimes& times, FrameLedger::Clock::time_point& at, const std::uint64_t count,
            const milliseconds gap, const bool paused)
        {
            for (std::uint64_t frame = 0; frame < count; ++frame)
            {
                at += gap;
                const FrameLedger::Arrival arrival = times.arrive(at, AsideSpan{}, milliseconds(0), paused);
                times.leave(at + milliseconds(1), milliseconds(1), arrival.mSpend);
            }
        }

        /// **A cut ends the stretch and the session goes on**, and a paused frame counts towards neither. The first
        /// arrival closes no frame, so 101 of them 10 ms apart are 100 frames; 50 more paused at 30 ms add none; the
        /// next stretch is 100 frames of 20 ms, and the session the 200 of both: its median, by nearest rank the
        /// hundredth, the last of the 10 ms ones.
        TEST(RtxSessionTimesTest, aCutEndsTheStretchAndThePausedFramesCountTowardsNeither)
        {
            FrameLedger::Clock::time_point at{ std::chrono::hours(1000) };
            SessionTimes times;
            run(times, at, 101, milliseconds(10), false);
            run(times, at, 50, milliseconds(30), true);

            const std::optional<Rtx::FrameTimeHistogram::Summary> first = times.closeStretch();
            ASSERT_TRUE(first.has_value());
            EXPECT_EQ(first->mFrames, 100u);
            EXPECT_EQ(first->mWorst.at(Rtx::Timing::Frame), 10.0);

            run(times, at, 100, milliseconds(20), false);
            const std::optional<Rtx::FrameTimeHistogram::Summary> second = times.closeStretch();
            ASSERT_TRUE(second.has_value());
            EXPECT_EQ(second->mFrames, 100u);
            EXPECT_EQ(second->mWorst.at(Rtx::Timing::Frame), 20.0);

            const Rtx::FrameTimeHistogram::Summary session = times.summariseSession();
            EXPECT_EQ(session.mFrames, 200u);
            EXPECT_EQ(session.mWorst.at(Rtx::Timing::Frame), 20.0);
        }

        /// **A stretch that tells nothing of itself is not said**: none with no frame, none with 99, and its frames
        /// are the session's all the same.
        TEST(RtxSessionTimesTest, aStretchTooShortToTellOfItselfIsTheSessionsAlone)
        {
            FrameLedger::Clock::time_point at{ std::chrono::hours(1000) };
            SessionTimes times;
            EXPECT_FALSE(times.closeStretch().has_value());

            run(times, at, 100, milliseconds(10), false);
            EXPECT_FALSE(times.closeStretch().has_value());
            EXPECT_EQ(times.summariseSession().mFrames, 99u);

            // The next stretch starts from nought: one more frame is no hundredth of the one that ended.
            run(times, at, 1, milliseconds(10), false);
            EXPECT_FALSE(times.closeStretch().has_value());
            EXPECT_EQ(times.summariseSession().mFrames, 100u);
        }
    }
}
