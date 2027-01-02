#include <chrono>
#include <cstdint>
#include <mutex>
#include <optional>
#include <semaphore>
#include <stdexcept>
#include <thread>

#include <gtest/gtest.h>

#include <components/common/locking/condition.hpp>
#include <components/common/locking/mutex.hpp>

namespace Common {
namespace {
using Clock = std::chrono::steady_clock;

/// **A wake with nothing ready goes back to waiting**: the waiter is woken once for nothing, and returns at the second
/// wake alone, with what it waited for.
TEST(ConditionTest, aWakeWithNothingReadyGoesBackToWaiting) {
    Mutex mutex("condition test");
    Condition condition;
    std::binary_semaphore asked(0);
    std::int32_t asks = 0;
    std::int32_t ready = 0;
    std::int32_t seen = 0;

    std::jthread waiter([&] {
        std::unique_lock lock(mutex);
        condition.wait(lock, [&] {
            ++asks;
            asked.release();
            return ready == 2;
        });
        seen = ready;
    });

    // Each asked for under the lock, so the waiter stands waiting by the time this holds it.
    for (std::int32_t woken = 1; woken <= 2; ++woken) {
        asked.acquire();
        const std::scoped_lock lock(mutex);
        EXPECT_EQ(asks, woken);
        EXPECT_EQ(seen, 0);
        ready = woken;
        condition.notifyOne();
    }
    waiter.join();

    EXPECT_EQ(asks, 3) << "before it waited, at the wake for nothing, and at the one it waited for";
    EXPECT_EQ(seen, 2);
}

/// **A deadline ends a wait**, answering whether what it waited for came, and the lock is held again either way.
TEST(ConditionTest, aDeadlineEndsAWait) {
    Mutex mutex("condition test");
    Condition condition;
    std::unique_lock lock(mutex);

    const Clock::time_point deadline = Clock::now() + std::chrono::milliseconds(5);
    EXPECT_FALSE(condition.waitUntil(lock, deadline, [] { return false; }));
    EXPECT_GE(Clock::now(), deadline);
    EXPECT_TRUE(lock.owns_lock());

    EXPECT_TRUE(condition.waitUntil(lock, Clock::now(), [] { return true; })) << "what is ready needs no time";

    condition.waitForAny(lock, Clock::now() + std::chrono::milliseconds(5));
    EXPECT_TRUE(lock.owns_lock());
}

/// A wait for any wake has no deadline where it is given none: it returns at a notify.
TEST(ConditionTest, aWaitForAnyReturnsAtANotify) {
    Mutex mutex("condition test");
    Condition condition;
    bool given = false;

    std::unique_lock lock(mutex);
    const std::jthread giver([&] {
        const std::scoped_lock held(mutex);
        given = true;
        condition.notifyAll();
    });
    while (!given) {
        condition.waitForAny(lock, std::nullopt);
    }
    EXPECT_TRUE(lock.owns_lock());
}

/// **What is waited for may throw**, and the lock is its holder's still, to unlock once.
TEST(ConditionTest, aThrowFromWhatIsWaitedForLeavesTheLockHeld) {
    Mutex mutex("condition test");
    Condition condition;
    std::unique_lock lock(mutex);

    EXPECT_THROW(condition.wait(lock, []() -> bool { throw std::runtime_error("unready"); }), std::runtime_error);
    EXPECT_TRUE(lock.owns_lock());

    bool free = true;
    std::jthread([&] { free = mutex.try_lock(); }).join();
    EXPECT_FALSE(free) << "the throw let the mutex go while its lock still counts as held";

    lock.unlock();
    EXPECT_TRUE(mutex.try_lock());
    mutex.unlock();
}
} // namespace
} // namespace Common
