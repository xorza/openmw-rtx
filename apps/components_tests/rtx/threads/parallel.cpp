#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <set>
#include <stdexcept>
#include <thread>
#include <vector>

#include <gtest/gtest.h>

#include <apps/components_tests/rtx/support/bound.hpp>
#include <components/platform/process.hpp>
#include <components/platform/thread.hpp>
#include <components/rtx/threads/parallel.hpp>

namespace Rtx
{
    namespace
    {
        /// Every index runs exactly once, whichever hand took it.
        TEST(RtxParallelTest, everyIndexRunsOnceAndTheRunWaitsForAllOfThem)
        {
            constexpr std::size_t count = 64;
            std::vector<std::atomic<std::int32_t>> ran(count);

            runInParallel(
                "parallel", count, Hands::Every, std::stop_token{}, [] { return 0; },
                [&](std::size_t at) { ++ran[at]; });

            for (std::size_t at = 0; at < count; ++at)
                EXPECT_EQ(ran[at].load(), 1) << "index " << at;
        }

        /// The first throw is what comes back, and every other index still runs.
        ///
        /// Index nought throws and the rest count themselves, so the count proves the run was not
        /// abandoned at the throw.
        TEST(RtxParallelTest, theFirstThrowComesBackAndTheRestOfTheBatchStillRuns)
        {
            constexpr std::size_t count = 32;
            std::atomic<std::size_t> ran{ 0 };

            const auto run = [&] {
                runInParallel(
                    "parallel", count, Hands::Every, std::stop_token{}, [] { return 0; },
                    [&](std::size_t at) {
                        if (at == 0)
                            throw std::runtime_error("nought");

                        ++ran;
                    });
            };

            EXPECT_THROW(run(), std::runtime_error);
            EXPECT_EQ(ran.load(), count - 1);
        }

        /// A body with state of its own: each copy counts the turns it took and adds them to the
        /// total when the hand it belongs to is done with it.
        struct Counting
        {
            explicit Counting(std::atomic<std::size_t>& total)
                : mTotal(&total)
            {
            }

            /// **The count is not copied.** A copy is made before the hand it is for has run, so it
            /// starts from nothing and reports only what it went on to do.
            Counting(const Counting& other)
                : mTotal(other.mTotal)
            {
            }

            Counting& operator=(const Counting&) = delete;

            ~Counting() { mTotal->fetch_add(mMine); }

            /// Read, let the other hands in, then write. **Its own field, so nothing here is owed
            /// a lock** — and the gap is what makes a body two hands shared lose what it counted
            /// every time rather than once in a while.
            void operator()(std::size_t)
            {
                const std::size_t was = mMine;
                std::this_thread::yield();
                mMine = was + 1;
            }

            std::atomic<std::size_t>* mTotal;
            std::size_t mMine = 0;
        };

        /// Each hand runs its own copy of the body, so a body that keeps state is not a race.
        ///
        /// **One callable invoked from every hand at once is undefined**, and nothing in the type
        /// system says so: a body whose `operator()` is const hides it, which is what every caller
        /// here happens to pass. The unlocked `++mMine` below is the statement of the contract, and
        /// the sum is exact only where no two hands shared the object it belongs to.
        TEST(RtxParallelTest, eachHandRunsItsOwnCopyOfTheBody)
        {
            constexpr std::size_t count = 64;
            std::atomic<std::size_t> counted{ 0 };

            runInParallel("parallel", count, Hands::Every, std::stop_token{}, [] { return 0; }, Counting(counted));

            EXPECT_EQ(counted.load(), count) << "the hands shared one body and lost what it counted";
        }

        /// Nothing to do is not a thread.
        TEST(RtxParallelTest, aRunOfNothingStartsNothing)
        {
            std::atomic<std::size_t> equipped{ 0 };

            runInParallel(
                "parallel", 0, Hands::Every, std::stop_token{}, [&] { return ++equipped; },
                [](std::size_t) { FAIL() << "a body ran for no index"; });

            EXPECT_EQ(equipped.load(), 0u);
        }

        /// **A stop asked of the caller's thread ends the batch early.** A million indices of a
        /// millisecond each would take minutes; the stop comes after the first, and the batch comes
        /// back with most of it never run.
        TEST(RtxParallelTest, aStopEndsTheBatchEarly)
        {
            constexpr std::size_t count = 1'000'000;
            std::atomic<std::size_t> ran{ 0 };
            std::atomic<bool> returned{ false };

            std::jthread runner = Platform::startThread("runner", [&](const std::stop_token& stop) {
                runInParallel(
                    "parallel", count, Hands::Every, stop, [] { return 0; },
                    [&](std::size_t) {
                        ++ran;
                        std::this_thread::sleep_for(std::chrono::milliseconds(1));
                    });
                returned = true;
            });
            for (const Testing::WaitBound bound(Testing::sHandOverPatience); ran == 0;)
            {
                ASSERT_FALSE(bound.passed()) << "the batch never began";
                std::this_thread::yield();
            }

            runner.request_stop();
            runner.join();
            EXPECT_TRUE(returned);
            EXPECT_LT(ran.load(), count) << "the batch ran whole past the stop";
        }

        /// **The caller is one of the hands**, so a batch never leaves the thread that asked for it
        /// idle. Every other hand holds its first index until the caller has taken one, so the
        /// others cannot run the batch out before the caller starts, however the system schedules
        /// them: a hand held a millisecond an index left the caller none under a loaded machine.
        TEST(RtxParallelTest, theCallerIsOneOfTheHands)
        {
            const std::size_t count = 4 * Platform::Process::usableCpuCount();
            const std::thread::id caller = std::this_thread::get_id();
            std::atomic<std::size_t> byCaller{ 0 };

            runInParallel(
                "parallel", count, Hands::Every, std::stop_token{}, [] { return 0; },
                [&](std::size_t) {
                    if (std::this_thread::get_id() == caller)
                    {
                        ++byCaller;
                        return;
                    }
                    for (const Testing::WaitBound bound(Testing::sHandOverPatience); byCaller == 0 && !bound.passed();)
                        std::this_thread::yield();
                });

            EXPECT_GT(byCaller.load(), 0u);

            // **Half the hands, and at least one**: no more threads than half the processors take
            // an index, the caller among them.
            std::mutex held;
            std::set<std::thread::id> hands;
            runInParallel(
                "parallel", count, Hands::Half, std::stop_token{}, [] { return 0; },
                [&](std::size_t) {
                    {
                        const std::scoped_lock hold(held);
                        hands.insert(std::this_thread::get_id());
                    }
                    std::this_thread::sleep_for(std::chrono::milliseconds(1));
                });

            EXPECT_EQ(hands.count(caller), 1u);
            EXPECT_LE(hands.size(), std::max<std::size_t>(1, Platform::Process::usableCpuCount() / 2));
        }

        /// **What a hand's equipment throws comes back as a body's would**, and that hand takes no
        /// index while the others take every one. The caller's equipment is the one that throws.
        TEST(RtxParallelTest, aThrowFromAHandsEquipmentComesBack)
        {
            if (Platform::Process::usableCpuCount() < 2)
                GTEST_SKIP() << "one hand, which is the caller's";

            constexpr std::size_t count = 64;
            const std::thread::id caller = std::this_thread::get_id();
            std::atomic<std::size_t> ran{ 0 };

            const auto run = [&] {
                runInParallel(
                    "parallel", count, Hands::Every, std::stop_token{},
                    [caller] {
                        if (std::this_thread::get_id() == caller)
                            throw std::runtime_error("unequipped");
                        return 0;
                    },
                    [&](std::size_t) { ++ran; });
            };

            EXPECT_THROW(run(), std::runtime_error);
            EXPECT_EQ(ran.load(), count);
        }
    }
}
