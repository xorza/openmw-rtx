#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <optional>
#include <semaphore>
#include <stop_token>
#include <string>
#include <thread>
#include <vector>

#include <gtest/gtest.h>

#include <components/common/vitals/deed.hpp>
#include <components/common/vitals/label.hpp>
#include <components/common/vitals/threadvitals.hpp>
#include <components/platform/thread.hpp>
#include <components/threads/thread.hpp>
#include <components/threads/threadsystem.hpp>
#include <components/threads/use.hpp>

namespace Threads {
namespace {
using Common::Doing;
using std::chrono::microseconds;
using std::chrono::milliseconds;

struct UseReaderTest : testing::Test {
    ThreadSystem mThreads{ 4 };
    UseReader mReader{ mThreads };

    void note(const Doing doing, const Common::Label name, const microseconds took) {
        Common::ThreadVitals::noteHere({ .mDoing = doing, .mLabel = name, .mTook = took });
    }

    static std::optional<DeedUse> deedOf(const ThreadsUse& use, const Doing doing, const Common::Label name) {
        const auto found = std::ranges::find_if(use.mDeeds, [&](const DeedUse& deed) {
            return deed.mDoing == doing && deed.mLabel == name;
        });
        return found == use.mDeeds.end() ? std::nullopt : std::optional(*found);
    }

    static std::optional<KindUse> kindOf(const ThreadsUse& use, const std::string& name) {
        const auto found = std::ranges::find(use.mKinds, name, &KindUse::mName);
        return found == use.mKinds.end() ? std::nullopt : std::optional(*found);
    }
};

/// **A reading holds what was done since the one before**, of every kind of thread together, its longest among it: 40
/// and 2 ms, and then 3 ms twice by two kinds, whose longest is 3 and not 40. What nobody did again has no row.
TEST_F(UseReaderTest, aReadingHoldsWhatWasDoneSinceTheLast) {
    note(Doing::Lock, "a lock", milliseconds(40));
    note(Doing::Lock, "a lock", milliseconds(2));
    note(Doing::Wait, "a wait", milliseconds(1));
    const std::optional<DeedUse> first = deedOf(mReader.take(), Doing::Lock, "a lock");
    ASSERT_TRUE(first.has_value());
    EXPECT_EQ(first->mCount, 2u);
    EXPECT_EQ(first->mSum, milliseconds(42));
    EXPECT_EQ(first->mLongest, milliseconds(40));

    note(Doing::Lock, "a lock", milliseconds(3));
    mThreads.start("other", Priority::Normal, [&] { note(Doing::Lock, "a lock", milliseconds(3)); });
    const ThreadsUse use = mReader.take();
    const std::optional<DeedUse> second = deedOf(use, Doing::Lock, "a lock");
    ASSERT_TRUE(second.has_value());
    EXPECT_EQ(second->mCount, 2u);
    EXPECT_EQ(second->mSum, milliseconds(6));
    EXPECT_GE(second->mLongest, milliseconds(3));
    EXPECT_LE(second->mLongest, microseconds(3188)) << "3 ms and 6.25%";
    EXPECT_FALSE(deedOf(use, Doing::Wait, "a wait").has_value());
    EXPECT_TRUE(mReader.take().mDeeds.empty());
}

/// **Every thread of the process is of a kind**: ours by the name they were started under, the hands of a batch with
/// them, the first thread, and one that no `ThreadSystem` started by its own name without its number. A kind's time
/// holds the threads that ended.
TEST_F(UseReaderTest, everyThreadOfTheProcessIsOfAKind) {
    const auto spin = [] {
        const std::chrono::steady_clock::time_point began = std::chrono::steady_clock::now();
        while (std::chrono::steady_clock::now() - began < milliseconds(5)) {
        }
    };
    mThreads.runInParallel(
        "a long name of a batch", 3, Hands::Every, Priority::Normal, std::stop_token(), [] { return 0; },
        [&](std::size_t) { spin(); }
    );
    std::atomic<bool> ends = false;
    std::binary_semaphore ran(0);
    std::jthread library = Platform::startThread("driver-7", [&] {
        spin();
        ran.release();
        ends.wait(false);
    });
    ran.acquire();

    const ThreadsUse use = mReader.take();
    ends = true;
    ends.notify_all();
    library.join();

    ASSERT_TRUE(kindOf(use, "main").has_value());
    EXPECT_TRUE(kindOf(use, "main")->mIsOurs);
    EXPECT_GE(kindOf(use, "main")->mAlive, 1u);
    EXPECT_GT(kindOf(use, "main")->mRan.count(), 0);
    ASSERT_TRUE(kindOf(use, "a long name of a batch").has_value());
    EXPECT_EQ(kindOf(use, "a long name of a batch")->mStarted, 2u) << "two beside the caller";
    EXPECT_EQ(kindOf(use, "a long name of a batch")->mAlive, 0u);
    EXPECT_GT(kindOf(use, "a long name of a batch")->mRan.count(), 0);
    ASSERT_TRUE(kindOf(use, "driver").has_value());
    EXPECT_FALSE(kindOf(use, "driver")->mIsOurs);
    EXPECT_EQ(kindOf(use, "driver")->mAlive, 1u);
}

/// **A batch is noted once for each hand, and its pieces as turns**: three pieces over three hands.
TEST_F(UseReaderTest, aBatchIsNotedForEachHandAndItsPiecesAsTurns) {
    mThreads.runInParallel(
        "batch", 3, Hands::Every, Priority::Normal, std::stop_token(), [] { return 0; },
        [](std::size_t) { std::this_thread::sleep_for(milliseconds(1)); }
    );
    const ThreadsUse use = mReader.take();
    ASSERT_TRUE(deedOf(use, Doing::Batch, "batch").has_value());
    EXPECT_EQ(deedOf(use, Doing::Batch, "batch")->mCount, 3u);
    ASSERT_TRUE(deedOf(use, Doing::Turn, "batch").has_value());
    EXPECT_EQ(deedOf(use, Doing::Turn, "batch")->mCount, 3u);
    EXPECT_LE(deedOf(use, Doing::Turn, "batch")->mSum, deedOf(use, Doing::Batch, "batch")->mSum);
}

/// **The longest in all is said first, no more of a kind than was asked, and nothing under a millisecond.**
TEST(ThreadsUseTest, theLongestIsSaidFirst) {
    const auto deed = [](const Doing doing, const Common::Label name, const std::uint64_t count, const microseconds sum,
                          const microseconds longest) {
        return DeedUse{ .mDoing = doing,
            .mLabel = name,
            .mCount = count,
            .mSum = sum,
            .mMedian = milliseconds(1),
            .mP99 = milliseconds(2),
            .mLongest = longest };
    };
    EXPECT_EQ(ThreadsUse{}.describe(5), "");
    EXPECT_EQ(
        (ThreadsUse{ .mKinds = {}, .mDeeds = { deed(Doing::Lock, "short", 1, microseconds(999), microseconds(999)) } }
                .describe(5)),
        ""
    );

    const ThreadsUse use{
        .mKinds = { { .mName = "main", .mRan = milliseconds(8), .mReady = milliseconds(2) },
            { .mName = "busy", .mRan = milliseconds(9), .mReady = microseconds(10) } },
        .mDeeds = { deed(Doing::Lock, "some", 2, milliseconds(3), milliseconds(2)),
            deed(Doing::Lock, "long", 2, microseconds(4500), milliseconds(3)),
            deed(Doing::BehindCall, "long", 1, microseconds(2500), microseconds(2500)),
            deed(Doing::Queued, "tiles", 7, milliseconds(20), milliseconds(9)),
            deed(Doing::Full, "texels", 3, microseconds(0), microseconds(0)),
            deed(Doing::Batch, "kernels", 4, milliseconds(40), milliseconds(10)),
            deed(Doing::Turn, "kernels", 9, milliseconds(30), milliseconds(8)) },
    };
    EXPECT_EQ(
        use.describe(5),
        "Waited longest for the locks: \"long\" 2 times for 4.5 ms, 3.0 at the longest, 2.5 of it behind a file; "
        "\"some\" 2 times for 3.0 ms, 2.0 at the longest\n"
        "Work lay in the queues: \"tiles\" 7 pieces, 1.0 ms at the median, 2.0 p99, 9.0 at the longest; \"texels\" "
        "full "
        "3 times\n"
        "Batches worked: \"kernels\" 75% of its hands' 40.0 ms, its longest piece 8.0\n"
        "Threads ran: \"busy\" 9.0 ms; \"main\" 8.0 ms and 2.0 ready with no CPU free"
    );
    EXPECT_TRUE(use.describe(1).ends_with("Threads ran: \"busy\" 9.0 ms")) << use.describe(1);
}
} // namespace
} // namespace Threads
