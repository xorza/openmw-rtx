#include <chrono>
#include <optional>

#include <gtest/gtest.h>

#include <apps/openmw/mwrender/framesaside.hpp>
#include <apps/openmw/mwrender/rtx/frame/frameledger.hpp>
#include <components/common/vitals/frameshare.hpp>
#include <components/rtx/renderer/framespend.hpp>

namespace MWRender {
namespace {
using Rtx::Timing;
using std::chrono::milliseconds;

/// A frame's own work, as the renderer fills it between its arrival and its exit.
Rtx::FrameSpend worked(const Rtx::FrameSpend& arrived, const double walkMs) {
    Rtx::FrameSpend spend = arrived;
    spend.at(Timing::Walk) = walkMs;
    return spend;
}

/// **The first frame of the world arrives through nothing**: no frame left before it, so it has no update, no
/// frame time and no present to answer for, whatever the loading screens before it presented and however
/// long the pacer held it, and it closes no frame. Read off a stamp no frame had set, its update was the
/// monotonic clock's whole age.
///
/// **The second closes the first**, with the gap it arrived through. The first arrived at 1000 ms and left
/// at 1012, its present 2; the second arrives at 1080 through 40 ms of the interface's frames, 6 of them
/// presents, and 15 hidden, held 3 by the pacer: 1080 − 1012 − 40 − 15 = 13 of update, 40 − 6 = 34 of the
/// interface, a frame of 1080 − 1000 = 80 and 2 + 6 = 8 presented. The frame it closes is the first's own
/// walk under the second's frame, update, interface, hidden and sleep, and under the states of its thread: 20 ran,
/// 7 ready and 48 in waits leave 80 − 75 = 5 unnamed, and the 9 in
/// calls are a share of them all.
TEST(RtxFrameLedgerTest, theFirstArrivalIsNoughtAndTheSecondClosesIt) {
    const FrameLedger::Clock::time_point origin{ std::chrono::hours(1000) };
    FrameLedger ledger;
    ledger.addInterfacePresent(milliseconds(9));

    const FrameLedger::Arrival first = ledger.arrive(
        origin + milliseconds(1000), AsideSpan{ .mInterface = milliseconds(700), .mHidden = milliseconds(50) },
        milliseconds(4), Common::FrameShare{ .mTook = milliseconds(900), .mRan = milliseconds(900) }
    );
    EXPECT_EQ(first.mSpend.mMs, Rtx::FrameSpend{}.mMs);
    EXPECT_FALSE(first.mClosed.has_value());
    ledger.leave(origin + milliseconds(1012), milliseconds(2), worked(first.mSpend, 5.0));

    ledger.addInterfacePresent(milliseconds(4));
    ledger.addInterfacePresent(milliseconds(2));
    const FrameLedger::Arrival second = ledger.arrive(
        origin + milliseconds(1080), AsideSpan{ .mInterface = milliseconds(40), .mHidden = milliseconds(15) },
        milliseconds(3),
        Common::FrameShare{ .mTook = milliseconds(80),
            .mRan = milliseconds(20),
            .mReady = milliseconds(7),
            .mNamed = milliseconds(48),
            .mInCalls = milliseconds(9) }
    );
    Rtx::FrameSpend arrived;
    arrived.at(Timing::Frame) = 80.0;
    arrived.at(Timing::Update) = 13.0;
    arrived.at(Timing::Interface) = 34.0;
    arrived.at(Timing::Hidden) = 15.0;
    arrived.at(Timing::Sleep) = 3.0;
    arrived.at(Timing::Present) = 8.0;
    arrived.at(Timing::Ran) = 20.0;
    arrived.at(Timing::Ready) = 7.0;
    arrived.at(Timing::Named) = 48.0;
    arrived.at(Timing::Unnamed) = 5.0;
    arrived.at(Timing::Files) = 9.0;
    EXPECT_EQ(second.mSpend.mMs, arrived.mMs);

    Rtx::FrameSpend closed = arrived;
    closed.at(Timing::Walk) = 5.0;
    closed.at(Timing::Present) = 0.0;
    ASSERT_TRUE(second.mClosed.has_value());
    EXPECT_EQ(second.mClosed->mMs, closed.mMs);

    // And the gap after it starts from nothing carried: no interface present, and the frame's own alone.
    ledger.leave(origin + milliseconds(1090), milliseconds(1), worked(second.mSpend, 7.0));
    const FrameLedger::Arrival third = ledger.arrive(origin + milliseconds(1100), AsideSpan{}, milliseconds(0), {});
    EXPECT_EQ(third.mSpend.at(Timing::Update), 10.0);
    EXPECT_EQ(third.mSpend.at(Timing::Interface), 0.0);
    EXPECT_EQ(third.mSpend.at(Timing::Frame), 20.0);
    EXPECT_EQ(third.mSpend.at(Timing::Present), 1.0);
    ASSERT_TRUE(third.mClosed.has_value());
    EXPECT_EQ(third.mClosed->at(Timing::Walk), 7.0);
    EXPECT_EQ(third.mClosed->at(Timing::Present), 8.0) << "the closed frame's own row, as it arrived";
}

/// **Every frame of the world carries the present of the one frame behind it, traced or not.** Three frames
/// under a cover, which trace nothing, present 3 ms each, and the traced frame after them carries 3 where it
/// carried 9: only a trace took the sum, so a menu's frames landed on the first frame traced.
TEST(RtxFrameLedgerTest, aFrameCarriesOneFramesPresentThoughTheFramesBehindItTracedNothing) {
    const FrameLedger::Clock::time_point origin{ std::chrono::hours(1000) };
    FrameLedger ledger;
    for (std::int64_t frame = 0; frame < 4; ++frame) {
        const FrameLedger::Arrival arrival
            = ledger.arrive(origin + milliseconds(10 * frame), AsideSpan{}, milliseconds(0), {});
        EXPECT_EQ(arrival.mSpend.at(Timing::Present), frame == 0 ? 0.0 : 3.0) << "frame " << frame;
        EXPECT_EQ(arrival.mSpend.at(Timing::Frame), frame == 0 ? 0.0 : 10.0) << "frame " << frame;
        EXPECT_EQ(arrival.mSpend.at(Timing::Update), frame == 0 ? 0.0 : 5.0) << "frame " << frame;
        ledger.leave(origin + milliseconds(10 * frame + 5), milliseconds(3), arrival.mSpend);
    }
}
} // namespace
} // namespace MWRender
