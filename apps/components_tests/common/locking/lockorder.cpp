#include <chrono>
#include <mutex>
#include <optional>
#include <shared_mutex>
#include <string_view>

#include <gtest/gtest.h>

#include <components/common/language/asserts.hpp>
#include <components/common/locking/condition.hpp>
#include <components/common/locking/mutex.hpp>
#include <components/common/vitals/lockorder.hpp>
#include <components/common/vitals/roletallies.hpp>
#include <components/common/vitals/threadvitals.hpp>
#include <components/testing/death.hpp>

namespace Common {
namespace {
/// **A pair closes a circle through any number of others**, and the circle names them all: a > b and b > c stand, a > c
/// is no circle, and c > a is one. It is forgotten, so what stood stands.
TEST(LockOrderTest, aCircleIsFoundThroughTheLocksBetween) {
    LockOrder order;
    EXPECT_EQ(order.note("a", "b"), std::nullopt);
    EXPECT_EQ(order.note("b", "c"), std::nullopt);
    EXPECT_EQ(order.note("a", "b"), std::nullopt) << "seen before";
    EXPECT_EQ(order.note("c", "a"), R"("c" > "a" > "b" > "c")");
    EXPECT_EQ(order.note("b", "a"), R"("b" > "a" > "b")");
    EXPECT_EQ(order.note("a", "c"), std::nullopt);
    EXPECT_EQ(order.note("c", "a"), R"("c" > "a" > "c")") << "the shortest";
    EXPECT_EQ(order.note("d", "a"), std::nullopt);
    EXPECT_EQ(order.note("c", "d"), R"("c" > "d" > "a" > "c")");
}

struct HeldLocksTest : testing::Test {
    RoleTallies mTallies;
    LockOrder mOrder;
    ThreadVitals mVitals{ "test", 1, mTallies, { mOrder } };
    Mutex mFirst{ "first" };
    Mutex mSecond{ "second" };

    void takeInOrder() {
        const std::scoped_lock outer(mFirst);
        const std::unique_lock inner(mSecond);
    }

    static constexpr std::string_view sCircle = R"(two orders.*"second" > "first" > "second")";
};

/// **Two locks taken in two orders are an assert at the second order**, though nothing hangs: whether the second is
/// taken whole, by readers, or again after a wait.
TEST_F(HeldLocksTest, twoOrdersAreAnAssert) {
    takeInOrder();
    takeInOrder();
    TestingOpenMW::expectAssertDies(
        [&] {
            const std::scoped_lock outer(mSecond);
            const std::unique_lock inner(mFirst);
        },
        sCircle
    );

    SharedMutex shared("first");
    TestingOpenMW::expectAssertDies(
        [&] {
            const std::scoped_lock outer(mSecond);
            const std::shared_lock inner(shared);
        },
        sCircle
    );

    Condition woken;
    TestingOpenMW::expectAssertDies(
        [&] {
            std::unique_lock outer(mFirst);
            const std::unique_lock inner(mSecond);
            woken.waitUntil(outer, std::chrono::steady_clock::now(), [] { return false; });
        },
        sCircle
    );
}

/// **A lock that is only tried can't hang**, so it is asked for under nothing, and what is asked for under it is.
TEST_F(HeldLocksTest, aTriedLockIsHeldAndNotWaitedFor) {
    takeInOrder();
    {
        const std::scoped_lock outer(mSecond);
        const std::unique_lock inner(mFirst, std::try_to_lock);
        EXPECT_TRUE(inner.owns_lock());
    }
    TestingOpenMW::expectAssertDies(
        [&] {
            const std::unique_lock outer(mSecond, std::try_to_lock);
            const std::unique_lock inner(mFirst);
        },
        sCircle
    );
}

/// **A lock let go is held no longer**, also one that was not the last taken, and two of one name are not checked.
TEST_F(HeldLocksTest, aLockLetGoIsUnderNothing) {
    Mutex third("third");
    {
        std::unique_lock outer(mSecond);
        const std::unique_lock inner(third, std::try_to_lock);
        outer.unlock();
        const std::scoped_lock after(mFirst);

        Mutex alsoFirst("first");
        const std::unique_lock also(alsoFirst);
    }
    if constexpr (sAssertsOn) {
        EXPECT_EQ(mOrder.note("first", "third"), R"("first" > "third" > "first")") << "it was held";
    }
    takeInOrder();
}

/// **A thread that asks for what it holds is an assert before it hangs**, and a lock that may be taken again is not.
TEST_F(HeldLocksTest, aLockAskedForTwiceIsAnAssert) {
    TestingOpenMW::expectAssertDies(
        [&] {
            const std::scoped_lock once(mFirst);
            mFirst.lock();
        },
        "asks for a lock that it holds"
    );

    RecursiveMutex again("again");
    const std::scoped_lock outer(again);
    const std::unique_lock between(mSecond);
    const std::scoped_lock inner(again);
}
} // namespace
} // namespace Common
