#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <optional>
#include <semaphore>
#include <thread>
#include <vector>

#include <gtest/gtest.h>

#include <components/common/locking/condition.hpp>
#include <components/common/locking/mutex.hpp>
#include <components/common/vitals/deed.hpp>
#include <components/common/vitals/frameshare.hpp>
#include <components/common/vitals/label.hpp>
#include <components/common/vitals/lockorder.hpp>
#include <components/common/vitals/roletallies.hpp>
#include <components/common/vitals/threadclock.hpp>
#include <components/common/vitals/threadslot.hpp>
#include <components/common/vitals/threadstand.hpp>
#include <components/common/vitals/threadvitals.hpp>

namespace Common {
namespace {
using Clock = std::chrono::steady_clock;
using std::chrono::milliseconds;
using std::chrono::nanoseconds;

struct ThreadVitalsTest : testing::Test {
    RoleTallies mTallies;
    LockOrder mOrder;
    std::vector<Tallied> mRows;

    /// What the thread's row for `doing` under `label` came to, or nothing where it has none.
    std::optional<Tally> tallyOf(const Doing doing, const Label label) {
        mRows.clear();
        mTallies.read(mRows);
        for (const Tallied& row : mRows) {
            if (row.mDoing == doing && row.mLabel == label) {
                return row.mTally;
            }
        }
        return std::nullopt;
    }
};

/// How a holder in these tests stands while it holds.
enum class Holds { Awake, AtIdle, InACall };

/// Takes `mutex` while a thread of the kind "holder" has it, which lets go 5 ms after this one begins to wait.
void waitFor(Mutex& mutex, const Holds holds) {
    RoleTallies others;
    LockOrder order;
    std::binary_semaphore held(0);
    std::binary_semaphore asked(0);
    const std::jthread holder([&] {
        const ThreadVitals own("holder", 1, others, { order });
        if (holds == Holds::AtIdle) {
            ThreadVitals::slotOfThisThread()->setIdle();
        }
        const std::scoped_lock lock(mutex);
        held.release();
        asked.acquire();
        std::optional<Stretch> call;
        if (holds == Holds::InACall) {
            call.emplace(Doing::Call, Label("read"));
        }
        std::this_thread::sleep_for(milliseconds(5));
    });
    held.acquire();
    asked.release();
    const std::scoped_lock lock(mutex);
}

/// **A lock that another held is noted once, and a free one never**, nor by a thread that has no vitals.
TEST_F(ThreadVitalsTest, aHeldLockIsNotedOnceAndAFreeOneNever) {
    Mutex mutex("tested");
    waitFor(mutex, Holds::Awake);

    const ThreadVitals own("waiter", 1, mTallies, { mOrder });
    {
        const std::scoped_lock lock(mutex);
    }
    EXPECT_TRUE(mutex.try_lock());
    mutex.unlock();
    EXPECT_FALSE(tallyOf(Doing::Lock, "tested").has_value()) << "free";

    waitFor(mutex, Holds::Awake);
    const std::optional<Tally> waited = tallyOf(Doing::Lock, "tested");
    ASSERT_TRUE(waited.has_value());
    EXPECT_EQ(waited->mCount, 1u);
    EXPECT_GT(waited->mSum, nanoseconds::zero());
    EXPECT_FALSE(tallyOf(Doing::BehindIdle, "tested").has_value());
    EXPECT_FALSE(tallyOf(Doing::BehindCall, "tested").has_value());
}

/// A wait for a holder that runs only where nothing else wants a CPU is counted beside the wait itself.
TEST_F(ThreadVitalsTest, aWaitForAHolderAtIdleIsSaid) {
    Mutex mutex("tested");
    const ThreadVitals own("waiter", 1, mTallies, { mOrder });
    waitFor(mutex, Holds::AtIdle);
    ASSERT_TRUE(tallyOf(Doing::BehindIdle, "tested").has_value());
    EXPECT_EQ(tallyOf(Doing::BehindIdle, "tested")->mSum, tallyOf(Doing::Lock, "tested")->mSum);
}

/// **What the holder stood in a call is part of the wait**, also where the call began after it: about 5 ms here, and
/// never more than the wait.
TEST_F(ThreadVitalsTest, theHoldersTimeInACallIsPartOfTheWait) {
    Mutex mutex("tested");
    const ThreadVitals own("waiter", 1, mTallies, { mOrder });
    waitFor(mutex, Holds::InACall);
    const std::optional<Tally> behind = tallyOf(Doing::BehindCall, "tested");
    ASSERT_TRUE(behind.has_value());
    EXPECT_EQ(behind->mCount, 1u);
    EXPECT_GT(behind->mSum, nanoseconds::zero());
    EXPECT_LE(behind->mSum, tallyOf(Doing::Lock, "tested")->mSum);
}

/// **A `Condition`'s wait is noted where it waited, and leaves its lock without a holder**: one that had nothing to
/// wait for is none, and who takes the lock meanwhile waits for nobody.
TEST_F(ThreadVitalsTest, aConditionsWaitIsNotedWhereItWaited) {
    Mutex mutex("tested");
    Condition condition;
    const ThreadVitals own("waiter", 1, mTallies, { mOrder });

    std::unique_lock lock(mutex);
    condition.wait(lock, [] { return true; });
    EXPECT_FALSE(tallyOf(Doing::Wait, "tested").has_value()) << "ready before it waited";

    bool isReady = false;
    const std::jthread teller([&] {
        const std::scoped_lock hold(mutex);
        isReady = true;
        condition.notifyOne();
    });
    condition.wait(lock, [&] { return isReady; });
    ASSERT_TRUE(tallyOf(Doing::Wait, "tested").has_value());
    EXPECT_EQ(tallyOf(Doing::Wait, "tested")->mCount, 1u);

    EXPECT_FALSE(condition.waitUntil(lock, Clock::now() + milliseconds(1), [] { return false; }));
    EXPECT_EQ(tallyOf(Doing::Wait, "tested")->mCount, 2u);
}

/// Vitals made where others stand take their place until they go, and the process has `sMost` slots: past them a thread
/// has none and notes all the same.
TEST_F(ThreadVitalsTest, aThreadPastTheLastSlotNotesAllTheSame) {
    EXPECT_EQ(ThreadVitals::ofThisThread(), nullptr);
    {
        const ThreadVitals outer("outer", 1, mTallies, { mOrder });
        EXPECT_EQ(ThreadVitals::slotOfThisThread()->getRole(), Label("outer"));
        {
            const ThreadVitals inner("inner", 1, mTallies, { mOrder });
            EXPECT_EQ(ThreadVitals::ofThisThread(), &inner);
            EXPECT_EQ(ThreadVitals::slotOfThisThread()->getRole(), Label("inner"));
        }
        EXPECT_EQ(ThreadVitals::ofThisThread(), &outer);
        EXPECT_EQ(ThreadVitals::slotOfThisThread()->getRole(), Label("outer"));
    }
    EXPECT_EQ(ThreadVitals::ofThisThread(), nullptr);
    EXPECT_EQ(ThreadVitals::slotOfThisThread(), nullptr);

    std::vector<ThreadSlot*> taken;
    while (ThreadSlot* const slot = ThreadSlot::take("filler", 1)) {
        taken.push_back(slot);
    }
    EXPECT_LE(taken.size(), ThreadSlot::sMost);
    {
        const ThreadVitals own("without", 1, mTallies, { mOrder });
        EXPECT_EQ(ThreadVitals::slotOfThisThread(), nullptr);
        {
            const Stretch call(Doing::Call, "read");
        }
        EXPECT_EQ(tallyOf(Doing::Call, "read")->mCount, 1u);
    }
    std::ranges::for_each(taken, &ThreadSlot::giveBack);
}

/// A clock whose every moment the test states, in milliseconds.
class StatedClock final : public ThreadClock {
public:
    ThreadMoment read() override { return mNow; }

    /// Lets `took` pass, of which the thread ran `ran` and was ready for `ready`.
    void pass(const milliseconds took, const milliseconds ran, const milliseconds ready) {
        mNow.mAt += took;
        mNow.mRan += ran;
        *mNow.mReady += ready;
    }

    ThreadMoment mNow{ .mReady = nanoseconds::zero(), .mPagesFetched = 5 };
};

/// **The states add up to the time that passed, and only what stood still counts as named.** 10 ms: 2 ran outside
/// anything; a wait of 5 in which 1 ran and 1 was ready, so 3 are named; 3 more with nothing noted, 1 of them ready, so
/// 2 are unnamed. Ran 3 + ready 2 + named 3 + unnamed 2 = 10.
TEST_F(ThreadVitalsTest, aFramesStatesAddUpToTheFrame) {
    StatedClock clock;
    clock.mNow.mRan = milliseconds(500);
    ThreadVitals own("frame", 1, mTallies, { mOrder }, &clock);

    clock.pass(milliseconds(2), milliseconds(2), milliseconds(0));
    {
        const WaitScope waited("the card");
        clock.pass(milliseconds(5), milliseconds(1), milliseconds(1));
    }
    clock.pass(milliseconds(3), milliseconds(0), milliseconds(1));
    clock.mNow.mPagesFetched = 7;

    const FrameShare share = own.takeFrameShare();
    EXPECT_EQ(share.mTook, milliseconds(10));
    EXPECT_EQ(share.mRan, milliseconds(3));
    EXPECT_EQ(share.mReady, milliseconds(2));
    EXPECT_EQ(share.mNamed, milliseconds(3));
    EXPECT_EQ(share.unnamed(), milliseconds(2));
    EXPECT_EQ(share.mPagesFetched, 2u);
    ASSERT_TRUE(share.mLongestWait.has_value());
    EXPECT_EQ(share.mLongestWait->mLabel, Label("the card"));
    EXPECT_EQ(share.mLongestWait->mTook, milliseconds(5)) << "whole, run or not";

    clock.pass(milliseconds(4), milliseconds(4), milliseconds(0));
    const FrameShare next = own.takeFrameShare();
    EXPECT_EQ(next.mTook, milliseconds(4)) << "since the last";
    EXPECT_EQ(next.mRan, milliseconds(4));
    EXPECT_EQ(next.mNamed, milliseconds(0));
    EXPECT_FALSE(next.mLongestWait.has_value());
    EXPECT_EQ(next.mInCalls, milliseconds(0));
    EXPECT_FALSE(next.mLongestCall.has_value());

    {
        const WaitScope waited("a job", "worker");
        clock.pass(milliseconds(2), milliseconds(0), milliseconds(0));
    }
    {
        const WaitScope waited("a batch", "hands");
        clock.pass(milliseconds(3), milliseconds(0), milliseconds(0));
    }
    {
        const WaitScope waited("the card");
        clock.pass(milliseconds(9), milliseconds(0), milliseconds(0));
    }
    const FrameShare mixed = own.takeFrameShare();
    ASSERT_TRUE(mixed.mLongestWait.has_value());
    EXPECT_EQ(mixed.mLongestWait->mLabel, Label("the card"));
    ASSERT_TRUE(mixed.mLongestForThread.has_value());
    EXPECT_EQ(mixed.mLongestForThread->mLabel, Label("a batch")) << "the card is no thread";
    EXPECT_FALSE(own.takeFrameShare().mLongestForThread.has_value());
}

/// **A stretch inside another is counted once**, and a call is no wait: 6 ms of a call with a wait of 4 in it, and a
/// wait of 1 after it, which is the longest of those that lay in no other. Where the system says nothing of the time
/// ready, it is among the unnamed.
TEST_F(ThreadVitalsTest, aStretchInsideAnotherIsCountedOnce) {
    StatedClock clock;
    ThreadVitals own("frame", 1, mTallies, { mOrder }, &clock);
    {
        Stretch call(Doing::Call, "read");
        call.setBytes(4096);
        call.setSubject(7);
        clock.pass(milliseconds(2), milliseconds(0), milliseconds(0));
        const WaitScope waited("inside");
        clock.pass(milliseconds(4), milliseconds(0), milliseconds(0));
    }
    {
        const WaitScope waited("after");
        clock.pass(milliseconds(1), milliseconds(0), milliseconds(0));
    }
    clock.pass(milliseconds(3), milliseconds(0), milliseconds(0));
    clock.mNow.mReady.reset();
    clock.mNow.mPagesFetched.reset();

    const FrameShare share = own.takeFrameShare();
    EXPECT_EQ(share.mNamed, milliseconds(7));
    EXPECT_EQ(share.unnamed(), milliseconds(3));
    EXPECT_FALSE(share.mReady.has_value());
    EXPECT_FALSE(share.mPagesFetched.has_value());
    ASSERT_TRUE(share.mLongestWait.has_value());
    EXPECT_EQ(share.mLongestWait->mLabel, Label("after"));
    EXPECT_EQ(share.mInCalls, milliseconds(6)) << "the wait in it is part of the call";
    ASSERT_TRUE(share.mLongestCall.has_value());
    EXPECT_EQ(share.mLongestCall->mLabel, Label("read"));
    EXPECT_EQ(share.mLongestCall->mBytes, 4096u);
    EXPECT_EQ(share.mLongestCall->mSubject, 7u);
    EXPECT_EQ(tallyOf(Doing::Wait, "inside")->mSum, milliseconds(4)) << "noted all the same";
}

/// What stands in the table for the thread `thread`, or nothing.
std::optional<ThreadStand> findStand(const std::uint64_t thread) {
    std::array<ThreadStand, ThreadSlot::sMost> stands{};
    std::memcpy(stands.data(), threadStands().data(), threadStands().size());
    const auto found = std::ranges::find(stands, thread, &ThreadStand::mThread);
    return found != stands.end() ? std::optional(*found) : std::nullopt;
}

/// **The table says what a thread stands in now**: the innermost, then the one around it again, then nothing, and no
/// thread once it has gone.
TEST_F(ThreadVitalsTest, theTableSaysWhatAThreadStandsIn) {
    constexpr std::uint64_t self = 0xFFFF'0001;
    {
        const ThreadVitals own("a thread of a very long name", self, mTallies, { mOrder });
        ASSERT_TRUE(findStand(self).has_value());
        EXPECT_STREQ(findStand(self)->mRole, "a thread of a very long") << "cut to what it holds";
        EXPECT_EQ(findStand(self)->mSince, 0);
        EXPECT_FALSE(findStand(self)->mIsIdle);
        ThreadVitals::slotOfThisThread()->setIdle();
        EXPECT_TRUE(findStand(self)->mIsIdle);
        {
            const WaitScope waited("kernels", "compile hand");
            const ThreadStand outer = *findStand(self);
            EXPECT_EQ(outer.mDoing, Doing::Wait);
            EXPECT_STREQ(outer.mWhat, "kernels");
            EXPECT_STREQ(outer.mBy, "compile hand");
            EXPECT_EQ(outer.mByThread, 0u);
            EXPECT_GT(outer.mSince, 0);
            {
                const Stretch locked(Doing::Lock, "cache", ThreadVitals::slotOfThisThread());
                EXPECT_EQ(findStand(self)->mDoing, Doing::Lock);
                EXPECT_STREQ(findStand(self)->mWhat, "cache");
                EXPECT_STREQ(findStand(self)->mBy, "a thread of a very long");
                EXPECT_EQ(findStand(self)->mByThread, self);
            }
            EXPECT_STREQ(findStand(self)->mWhat, "kernels");
            EXPECT_EQ(findStand(self)->mSince, outer.mSince) << "since it began";
            EXPECT_EQ(findStand(self)->mByThread, 0u);
        }
        EXPECT_EQ(findStand(self)->mSince, 0);
    }
    EXPECT_FALSE(findStand(self).has_value());
}
} // namespace
} // namespace Common
