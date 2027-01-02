#include "threadvitals.hpp"

#include <algorithm>
#include <chrono>
#include <utility>

#include "deed.hpp"
#include "label.hpp"
#include "roletallies.hpp"
#include "threadslot.hpp"

namespace Common {
ThreadVitals::ThreadVitals(const Label role, RoleTallies& tallies)
    : mTallies(tallies)
    , mSlot(ThreadSlot::take(role))
    , mBefore(std::exchange(sOfThisThread, this)) {
    sSlotOfThisThread = mSlot;
}

ThreadVitals::~ThreadVitals() {
    sOfThisThread = mBefore;
    sSlotOfThisThread = mBefore != nullptr ? mBefore->mSlot : nullptr;
    if (mSlot != nullptr) {
        mSlot->giveBack();
    }
}

void ThreadVitals::note(const Deed& deed) {
    mTallies.add(deed);
}

Stretch::Stretch(const Doing doing, const Label label, const ThreadSlot* const on)
    : mVitals(ThreadVitals::ofThisThread())
    , mOn(on)
    , mDeed{ .mDoing = doing, .mLabel = label } {
    if (mVitals == nullptr) {
        return;
    }
    mDeed.mBegan = std::chrono::steady_clock::now();
    if (doing == Doing::Call && mVitals->mSlot != nullptr) {
        mVitals->mSlot->beginCall(mDeed.mBegan);
    }
    // Read now: the thread may end, and its slot be another's, before this wait does.
    if (mOn != nullptr) {
        mDeed.mBy = mOn->getRole();
        mOnIsIdle = mOn->isIdle();
        mOnInCalls = mOn->timeInCalls(mDeed.mBegan);
    }
}

Stretch::~Stretch() {
    if (mVitals == nullptr) {
        return;
    }
    const std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now();
    mDeed.mTook = now - mDeed.mBegan;
    if (mDeed.mDoing == Doing::Call && mVitals->mSlot != nullptr) {
        mVitals->mSlot->endCall(mDeed.mTook);
    }
    if (mOn != nullptr) {
        mDeed.mByInCalls
            = std::clamp(mOn->timeInCalls(now) - mOnInCalls, std::chrono::nanoseconds::zero(), mDeed.mTook);
    }
    mVitals->note(mDeed);
    if (mDeed.mDoing != Doing::Lock) {
        return;
    }
    if (mOnIsIdle) {
        Deed behind = mDeed;
        behind.mDoing = Doing::BehindIdle;
        mVitals->note(behind);
    }
    if (mDeed.mByInCalls > std::chrono::nanoseconds::zero()) {
        Deed behind = mDeed;
        behind.mDoing = Doing::BehindCall;
        behind.mTook = mDeed.mByInCalls;
        mVitals->note(behind);
    }
}
} // namespace Common
