#include <algorithm>
#include <chrono>
#include <mutex>
#include <optional>
#include <semaphore>
#include <thread>
#include <vector>

#include <gtest/gtest.h>

#include <components/common/locking/condition.hpp>
#include <components/common/locking/mutex.hpp>
#include <components/common/vitals/deed.hpp>
#include <components/common/vitals/label.hpp>
#include <components/common/vitals/roletallies.hpp>
#include <components/common/vitals/threadslot.hpp>
#include <components/common/vitals/threadvitals.hpp>

namespace Common {
namespace {
using Clock = std::chrono::steady_clock;
using std::chrono::milliseconds;
using std::chrono::nanoseconds;

struct ThreadVitalsTest : testing::Test {
    RoleTallies mTallies;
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
    std::binary_semaphore held(0);
    std::binary_semaphore asked(0);
    const std::jthread holder([&] {
        const ThreadVitals own("holder", others);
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

    const ThreadVitals own("waiter", mTallies);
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
    const ThreadVitals own("waiter", mTallies);
    waitFor(mutex, Holds::AtIdle);
    ASSERT_TRUE(tallyOf(Doing::BehindIdle, "tested").has_value());
    EXPECT_EQ(tallyOf(Doing::BehindIdle, "tested")->mSum, tallyOf(Doing::Lock, "tested")->mSum);
}

/// **What the holder stood in a call is part of the wait**, also where the call began after it: about 5 ms here, and
/// never more than the wait.
TEST_F(ThreadVitalsTest, theHoldersTimeInACallIsPartOfTheWait) {
    Mutex mutex("tested");
    const ThreadVitals own("waiter", mTallies);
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
    const ThreadVitals own("waiter", mTallies);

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
        const ThreadVitals outer("outer", mTallies);
        EXPECT_EQ(ThreadVitals::slotOfThisThread()->getRole(), Label("outer"));
        {
            const ThreadVitals inner("inner", mTallies);
            EXPECT_EQ(ThreadVitals::ofThisThread(), &inner);
            EXPECT_EQ(ThreadVitals::slotOfThisThread()->getRole(), Label("inner"));
        }
        EXPECT_EQ(ThreadVitals::ofThisThread(), &outer);
        EXPECT_EQ(ThreadVitals::slotOfThisThread()->getRole(), Label("outer"));
    }
    EXPECT_EQ(ThreadVitals::ofThisThread(), nullptr);
    EXPECT_EQ(ThreadVitals::slotOfThisThread(), nullptr);

    std::vector<ThreadSlot*> taken;
    while (ThreadSlot* const slot = ThreadSlot::take("filler")) {
        taken.push_back(slot);
    }
    EXPECT_LE(taken.size(), ThreadSlot::sMost);
    {
        const ThreadVitals own("without", mTallies);
        EXPECT_EQ(ThreadVitals::slotOfThisThread(), nullptr);
        {
            const Stretch call(Doing::Call, "read");
        }
        EXPECT_EQ(tallyOf(Doing::Call, "read")->mCount, 1u);
    }
    std::ranges::for_each(taken, &ThreadSlot::giveBack);
}
} // namespace
} // namespace Common
