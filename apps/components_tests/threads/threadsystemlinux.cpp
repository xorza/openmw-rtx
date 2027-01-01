#include <array>
#include <barrier>
#include <cstddef>
#include <cstdint>
#include <stop_token>

#include <gtest/gtest.h>

#include <pthread.h>
#include <sched.h>

#include <components/threads/thread.hpp>
#include <components/threads/threadsystem.hpp>

namespace Threads {
namespace {
std::int32_t policyOfThisThread() {
    std::int32_t policy = -1;
    sched_param param{};
    EXPECT_EQ(pthread_getschedparam(pthread_self(), &policy, &param), 0);
    return policy;
}

/// A thread runs at the priority it was started with, and a batch at idle lowers the thread that called it too, which
/// stays so; one at normal priority lowers none.
TEST(ThreadSystemTest, aThreadRunsAtThePriorityItWasStartedWith) {
    ThreadSystem threads(2);
    for (const Priority priority : { Priority::Normal, Priority::Idle }) {
        const std::int32_t expected = priority == Priority::Idle ? SCHED_IDLE : SCHED_OTHER;
        std::int32_t alone = -1;
        std::array<std::int32_t, 2> batch{ -1, -1 };
        std::int32_t caller = -1;
        {
            const Thread thread = threads.start("alone", priority, [&] { alone = policyOfThisThread(); });
            // On a thread of its own, or the test's would stay at idle for every test after it.
            const Thread starter = threads.start("caller", Priority::Normal, [&] {
                std::barrier bothHere(2);
                threads.runInParallel(
                    "batch", batch.size(), Hands::Every, priority, std::stop_token{}, [] { return 0; },
                    [&](const std::size_t at) {
                        bothHere.arrive_and_wait();
                        batch.at(at) = policyOfThisThread();
                    }
                );
                caller = policyOfThisThread();
            });
        }
        EXPECT_EQ(alone, expected);
        EXPECT_EQ(batch[0], expected);
        EXPECT_EQ(batch[1], expected);
        EXPECT_EQ(caller, expected);
    }
}
} // namespace
} // namespace Threads
