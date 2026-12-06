#include "standwait.hpp"

#include <algorithm>
#include <cassert>

#include <components/rtx/common/clock.hpp>

namespace MWRender
{
    StandWait::StandWait(const std::chrono::steady_clock::duration patience)
        : mPatience(patience)
    {
    }

    std::uint32_t StandWait::leftOf(const Rtx::WorldLack& lack)
    {
        if (lack.isWhole())
            return 0;
        return std::max(1u, lack.mCellsToStand + lack.mMissing.total());
    }

    bool StandWait::begin(const Covered& first, const std::chrono::steady_clock::time_point now)
    {
        assert(mCovers == 0 && "a wait begun twice");
        mCovers = 1;
        mLacked = first.mLack;
        mNearLacked = first.mNearLack;
        mCount = mLeft = mLeast = leftOf(first.mLack);
        mBegan = mNearer = now;
        if (first.mNearLack.lacksNothing())
            mNearStoodMs = 0.0;
        return mLeft > 0;
    }

    StandWait::Next StandWait::covered(const Covered& after, const std::chrono::steady_clock::time_point now)
    {
        assert(mCovers > 0 && "a cover handed to a wait that never began");
        assert(mLeft > 0 && "a cover handed to a wait that stood whole");
        ++mCovers;
        const std::uint32_t before = mLeft;
        mLeft = leftOf(after.mLack);

        // Before the hold's end alone: what stands with the rest was held for the whole of it.
        if (mLeft > 0 && after.mNearLack.lacksNothing() && !mNearStoodMs.has_value())
            mNearStoodMs = Rtx::since(mBegan, now);
        if (mLeft < mLeast)
        {
            mLeast = mLeft;
            mNearer = now;
        }
        mGaveUp = mLeft > 0 && now - mNearer > mPatience;

        if (mLeft == 0)
            return Next::Whole;
        if (mGaveUp)
            return Next::GaveUp;
        return mLeft >= before ? Next::AwaitCell : Next::CoverAgain;
    }

    Rtx::JobProgress StandWait::getProgress() const
    {
        return Rtx::JobProgress::of(mCount - std::min(mLeft, mCount), mCount, mLeft == 0 || mGaveUp);
    }

    Rtx::CrossingHold StandWait::getHold(const std::chrono::steady_clock::time_point now) const
    {
        const double heldMs = Rtx::since(mBegan, now);
        return Rtx::CrossingHold{
            .mMs = heldMs,
            .mNearMs = mNearStoodMs.value_or(heldMs),
            .mCovers = mCovers,
            .mLacked = mLacked,
            .mNearLacked = mNearLacked,
        };
    }
}
