#include "threadvitals.hpp"

#include <algorithm>
#include <cassert>
#include <chrono>
#include <cstdint>
#include <optional>
#include <utility>

#include "deed.hpp"
#include "deedlog.hpp"
#include "frameshare.hpp"
#include "label.hpp"
#include "roletallies.hpp"
#include "threadclock.hpp"
#include "threadslot.hpp"

namespace Common {
namespace {
/// How long a thread ran or was ready between two moments of it.
std::chrono::nanoseconds awakeBetween(const ThreadMoment& began, const ThreadMoment& ended) {
    const auto nought = std::chrono::nanoseconds::zero();
    return (ended.mRan - began.mRan) + (ended.mReady.value_or(nought) - began.mReady.value_or(nought));
}
} // namespace

ThreadVitals::ThreadVitals(
    const Label role,
    const std::uint64_t thread,
    RoleTallies& tallies,
    const Shared& shared,
    ThreadClock* const clock
)
    : mRole(role)
    , mThread(thread)
    , mTallies(tallies)
    , mLog(shared.mLog)
    , mSlot(ThreadSlot::take(role, thread))
    , mBefore(std::exchange(sOfThisThread, this))
    , mHeldLocks(shared.mOrder) {
    sSlotOfThisThread = mSlot;
    if (clock != nullptr) {
        mMeasured.emplace(Measured{ .mClock = *clock, .mBegan = clock->read() });
    }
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
    if (mLog != nullptr) {
        mLog->add(mThread, mRole, deed);
    }
}

FrameShare ThreadVitals::takeFrameShare() {
    assert(mMeasured.has_value() && "the share of a thread whose time is not told apart");
    assert(mMeasured->mDepth == 0 && "a frame's share taken inside a stretch of it");

    const ThreadMoment now = mMeasured->mClock.read();
    const ThreadMoment& began = mMeasured->mBegan;
    FrameShare share{ .mTook = now.mAt - began.mAt,
        .mRan = now.mRan - began.mRan,
        .mNamed = mMeasured->mNamed,
        .mInCalls = mMeasured->mInCalls,
        .mLongestWait = mMeasured->mLongestWait,
        .mLongestForThread = mMeasured->mLongestForThread,
        .mLongestCall = mMeasured->mLongestCall };
    if (now.mReady.has_value() && began.mReady.has_value()) {
        share.mReady = *now.mReady - *began.mReady;
    }
    if (now.mPagesFetched.has_value() && began.mPagesFetched.has_value()) {
        share.mPagesFetched = *now.mPagesFetched - *began.mPagesFetched;
    }
    mMeasured.emplace(Measured{ .mClock = mMeasured->mClock, .mBegan = now });
    return share;
}

Stretch::Stretch(const Doing doing, const Label label, const ThreadSlot* const on)
    : mVitals(ThreadVitals::ofThisThread())
    , mOn(on)
    , mDeed{ .mDoing = doing, .mLabel = label } {
    if (mVitals == nullptr) {
        return;
    }
    if (mVitals->mMeasured.has_value()) {
        ++mVitals->mMeasured->mDepth;
        mBegan = mVitals->mMeasured->mClock.read();
        mDeed.mBegan = mBegan.mAt;
    } else {
        mDeed.mBegan = std::chrono::steady_clock::now();
    }
    if (doing == Doing::Call && mVitals->mSlot != nullptr) {
        mVitals->mSlot->beginCall(mDeed.mBegan);
    }
    // Read now: the thread may end, and its slot be another's, before this wait does.
    if (mOn != nullptr) {
        mDeed.mBy = mOn->getRole();
        mOnIsIdle = mOn->isIdle();
        mOnInCalls = mOn->timeInCalls(mDeed.mBegan);
    }
    mOuter = std::exchange(mVitals->mStretch, this);
    tellSlot();
}

void Stretch::setBy(const Label role) {
    mDeed.mBy = role;
    if (mVitals != nullptr) {
        tellSlot();
    }
}

void Stretch::tellSlot() const {
    if (mVitals->mSlot != nullptr) {
        mVitals->mSlot->stand(mDeed, mOn);
    }
}

Stretch::~Stretch() {
    if (mVitals == nullptr) {
        return;
    }
    mVitals->mStretch = mOuter;
    if (mOuter != nullptr) {
        mOuter->tellSlot();
    } else if (mVitals->mSlot != nullptr) {
        mVitals->mSlot->standInNothing();
    }
    std::optional<ThreadVitals::Measured>& measured = mVitals->mMeasured;
    const ThreadMoment ended
        = measured.has_value() ? measured->mClock.read() : ThreadMoment{ .mAt = std::chrono::steady_clock::now() };
    const std::chrono::steady_clock::time_point now = ended.mAt;
    mDeed.mTook = now - mDeed.mBegan;
    if (mDeed.mDoing == Doing::Call && mVitals->mSlot != nullptr) {
        mVitals->mSlot->endCall(mDeed.mTook);
    }
    if (mOn != nullptr) {
        mDeed.mByInCalls
            = std::clamp(mOn->timeInCalls(now) - mOnInCalls, std::chrono::nanoseconds::zero(), mDeed.mTook);
    }
    // One inside another is part of it, and counted once.
    if (measured.has_value() && --measured->mDepth == 0) {
        measured->mNamed += std::max(mDeed.mTook - awakeBetween(mBegan, ended), std::chrono::nanoseconds::zero());
        const bool isCall = mDeed.mDoing == Doing::Call;
        if (isCall) {
            measured->mInCalls += mDeed.mTook;
        }
        const auto keepLonger = [this](std::optional<Deed>& longest) {
            if (!longest.has_value() || longest->mTook < mDeed.mTook) {
                longest = mDeed;
            }
        };
        keepLonger(isCall ? measured->mLongestCall : measured->mLongestWait);
        if (!isCall && mDeed.mBy.has_value()) {
            keepLonger(measured->mLongestForThread);
        }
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

WorkScope::WorkScope(const Doing doing, const Label label)
    : mDeed{ .mDoing = doing, .mLabel = label, .mBegan = std::chrono::steady_clock::now() } {}

WorkScope::~WorkScope() {
    mDeed.mTook = std::chrono::steady_clock::now() - mDeed.mBegan;
    ThreadVitals::noteHere(mDeed);
}

void noteTaken(const Label queue, const std::chrono::steady_clock::time_point asked) {
    ThreadVitals::noteHere(
        { .mDoing = Doing::Queued, .mLabel = queue, .mBegan = asked, .mTook = std::chrono::steady_clock::now() - asked }
    );
}
} // namespace Common
