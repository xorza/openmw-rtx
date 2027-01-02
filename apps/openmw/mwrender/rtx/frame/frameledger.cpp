#include "frameledger.hpp"

#include <cassert>
#include <chrono>
#include <utility>

#include <components/common/time/clock.hpp>
#include <components/common/vitals/frameshare.hpp>

namespace MWRender {
FrameLedger::Arrival FrameLedger::arrive(
    const Clock::time_point now,
    const AsideSpan& aside,
    const Clock::duration held,
    const Common::FrameShare& share
) {
    assert(!mArrived.has_value() && "a frame of the world arrived inside another");
    mArrived = now;

    const Clock::duration presents = std::exchange(mPresents, Clock::duration::zero());
    const Clock::duration interfacePresents = std::exchange(mInterfacePresents, Clock::duration::zero());
    if (!mBehind.has_value()) {
        return {};
    }

    // In the clock's own ticks, so the three parts sum to the gap exactly. Both spans lie between the world's
    // frame leaving and the next arriving, and the interface's presents inside its own span (`AsideSpan`).
    const Clock::duration update = (now - mBehind->mLeft) - aside.mInterface - aside.mHidden;
    const Clock::duration interface = aside.mInterface - interfacePresents;
    assert(update >= Clock::duration::zero());
    assert(interface >= Clock::duration::zero());

    Arrival arrival;
    arrival.mSpend.at(Rtx::Timing::Frame) = Common::millisecondsOf(now - mBehind->mArrived);
    arrival.mSpend.at(Rtx::Timing::Update) = Common::millisecondsOf(update);
    arrival.mSpend.at(Rtx::Timing::Interface) = Common::millisecondsOf(interface);
    arrival.mSpend.at(Rtx::Timing::Hidden) = Common::millisecondsOf(aside.mHidden);
    arrival.mSpend.at(Rtx::Timing::Sleep) = Common::millisecondsOf(held);
    arrival.mSpend.at(Rtx::Timing::Present) = Common::millisecondsOf(presents);
    arrival.mSpend.at(Rtx::Timing::Ran) = Common::millisecondsOf(share.mRan);
    arrival.mSpend.at(Rtx::Timing::Ready)
        = Common::millisecondsOf(share.mReady.value_or(std::chrono::nanoseconds::zero()));
    arrival.mSpend.at(Rtx::Timing::Named) = Common::millisecondsOf(share.mNamed);
    arrival.mSpend.at(Rtx::Timing::Unnamed) = Common::millisecondsOf(share.unnamed());
    arrival.mSpend.at(Rtx::Timing::Files) = Common::millisecondsOf(share.mInCalls);
    arrival.mClosed = mBehind->mSpend.closedBy(arrival.mSpend);
    return arrival;
}

void FrameLedger::addInterfacePresent(const Clock::duration took) {
    mPresents += took;
    mInterfacePresents += took;
}

void FrameLedger::leave(const Clock::time_point now, const Clock::duration present, const Rtx::FrameSpend& spend) {
    assert(mArrived.has_value() && "a frame of the world left that never arrived");
    mPresents += present;
    mBehind = Behind{ .mArrived = *mArrived, .mLeft = now, .mSpend = spend };
    mArrived.reset();
}
} // namespace MWRender
