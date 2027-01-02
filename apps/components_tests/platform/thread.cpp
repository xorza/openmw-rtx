#include <atomic>
#include <chrono>
#include <cstdlib>
#include <exception>
#include <memory>
#include <stop_token>
#include <string>
#include <thread>

#include <gtest/gtest.h>

#include <components/common/vitals/threadclock.hpp>
#include <components/platform/thread.hpp>

namespace Platform {
namespace {
/// A thread starts under the name it was made with, cut to the fifteen characters Linux
/// keeps, and under the terminate handler of the thread that made it: MSVC would otherwise
/// start it on the default, which aborts and says nothing.
TEST(PlatformThreadTest, aThreadStartsNamedAndUnderItsMakersTerminateHandler) {
    const std::terminate_handler before = std::set_terminate([] { std::abort(); });
    const std::terminate_handler ours = std::get_terminate();

    std::string named;
    std::string cut;
    std::terminate_handler seen = nullptr;
    {
        const std::jthread thread = startThread("cell reader", [&] {
            named = nameOfThisThread();
            seen = std::get_terminate();
        });
    }
    {
        const std::jthread thread = startThread("a name of twenty chars", [&] { cut = nameOfThisThread(); });
    }
    std::set_terminate(before);

    EXPECT_EQ(named, "cell reader");
    EXPECT_EQ(cut, "a name of twent") << "fifteen characters on every system";
    EXPECT_EQ(seen, ours);
}

/// **A thread's CPU time is what it ran, not what it waited**: a sleep of 50 ms adds less than the
/// sleep, and a spin moves it by at least a millisecond within a second of the wall. Windows counts
/// it in ticks of 15.6 ms, so the spin's bound waits out a tick, and a tick's credit may pass the
/// wall the spin took, which no assertion here reads.
TEST(PlatformThreadTest, aThreadsCpuTimeCountsWorkAndNotASleep) {
    const std::chrono::nanoseconds beforeSleep = cpuTimeOfThisThread();
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    EXPECT_LT(cpuTimeOfThisThread() - beforeSleep, std::chrono::milliseconds(50));

    const auto began = std::chrono::steady_clock::now();
    const std::chrono::nanoseconds beforeSpin = cpuTimeOfThisThread();
    std::chrono::nanoseconds spun{};
    while (spun < std::chrono::milliseconds(1) && std::chrono::steady_clock::now() - began < std::chrono::seconds(1)) {
        spun = cpuTimeOfThisThread() - beforeSpin;
    }
    EXPECT_GE(spun, std::chrono::milliseconds(1)) << "a second's spin ran no CPU";
}

/// **The clock of a thread says what it ran between two readings a frame apart**: of 20 ms of spinning all but what it
/// was ready in, and of a sleep of 20 ms less than half. A busy machine may take the CPU away, so where the system does
/// not say for how long, only that it ran no more than passed.
TEST(PlatformThreadTest, aThreadsClockTellsTheTimeItRanFromTheTimeItSlept) {
    using std::chrono::milliseconds;
    const std::unique_ptr<Common::ThreadClock> clock = clockOfThisThread();
    std::this_thread::sleep_for(milliseconds(1));

    const Common::ThreadMoment began = clock->read();
    while (std::chrono::steady_clock::now() - began.mAt < milliseconds(20)) {
    }
    const Common::ThreadMoment spun = clock->read();
    std::this_thread::sleep_for(milliseconds(20));
    const Common::ThreadMoment slept = clock->read();

    EXPECT_GE(spun.mAt - began.mAt, milliseconds(20));
    EXPECT_GT(spun.mRan, began.mRan);
    EXPECT_LE(spun.mRan - began.mRan, (spun.mAt - began.mAt) * 21 / 20) << "a twentieth for the clocks' own rates";
    EXPECT_LT(slept.mRan - spun.mRan, milliseconds(10));
    ASSERT_EQ(began.mReady.has_value(), spun.mReady.has_value());
    if (spun.mReady.has_value()) {
        EXPECT_GE((spun.mRan - began.mRan) + (*spun.mReady - *began.mReady), milliseconds(19));
    }
}

/// A stop ends the sleep at once and says so; one asked before the sleep ends it before it
/// starts; a token with no stop state sleeps the period out. Bounds of a second, against a
/// period of a minute, so a loaded machine cannot pass the wrong answer.
TEST(PlatformThreadTest, aStopEndsTheSleepAndSaysSo) {
    const auto now = [] { return std::chrono::steady_clock::now(); };

    EXPECT_TRUE(sleepUnlessStopped(std::stop_token(), std::chrono::milliseconds(1)));

    std::atomic<bool> sleeping = false;
    std::atomic<bool> slept = true;
    const auto began = now();
    {
        const std::jthread thread = startThread("sleeper", [&](const std::stop_token& stop) {
            sleeping = true;
            slept = sleepUnlessStopped(stop, std::chrono::minutes(1));
        });
        while (!sleeping) {
            std::this_thread::yield();
        }
    }
    EXPECT_FALSE(slept);
    EXPECT_LT(now() - began, std::chrono::seconds(1)) << "the stop did not end the sleep";

    std::stop_source asked;
    asked.request_stop();
    const auto again = now();
    EXPECT_FALSE(sleepUnlessStopped(asked.get_token(), std::chrono::minutes(1)));
    EXPECT_LT(now() - again, std::chrono::seconds(1));
}
} // namespace
} // namespace Platform
