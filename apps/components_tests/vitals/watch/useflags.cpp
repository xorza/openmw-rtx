#include <chrono>
#include <cstddef>
#include <span>
#include <vector>

#include <gtest/gtest.h>

#include <components/common/vitals/deed.hpp>
#include <components/disk/use.hpp>
#include <components/threads/use.hpp>
#include <components/vitals/board.hpp>
#include <components/vitals/incident.hpp>
#include <components/vitals/watch/useflags.hpp>

namespace Vitals {
namespace {
using std::chrono::microseconds;
using std::chrono::milliseconds;

/// **A lock may be waited for a millisecond behind an idle thread or behind a file, and a file opened sixteen times.**
/// Each is raised by its own name, and a lock that was waited for behind neither is not.
TEST(UseFlagsTest, eachUseIsRaisedPastItsLimit) {
    Board board{ std::span<std::byte>() };
    std::vector<Incident> raised;
    const auto raise = [&](const Threads::ThreadsUse& threads, const Disk::DiskUse& disk) {
        raiseUse(board, threads, disk);
        board.takeRaised(raised);
    };

    Threads::ThreadsUse threads;
    threads.mDeeds = { { .mDoing = Common::Doing::BehindIdle,
                           .mLabel = "driver call",
                           .mCount = 3,
                           .mSum = milliseconds(2),
                           .mLongest = milliseconds(1) },
        { .mDoing = Common::Doing::BehindCall,
            .mLabel = "object cache",
            .mCount = 1,
            .mSum = milliseconds(1),
            .mLongest = milliseconds(1) },
        { .mDoing = Common::Doing::Lock,
            .mLabel = "scene",
            .mCount = 1,
            .mSum = milliseconds(90),
            .mLongest = milliseconds(90) } };
    Disk::DiskUse disk;
    disk.mOpenedAgain = { { .mName = "morrowind.esm", .mFigures = { .mOpens = 16 } } };
    raise(threads, disk);
    EXPECT_TRUE(raised.empty());

    threads.mDeeds[0].mLongest += microseconds(1);
    threads.mDeeds[1].mLongest += microseconds(500);
    disk.mOpenedAgain[0].mFigures.mOpens = 17;
    raise(threads, disk);
    ASSERT_EQ(raised.size(), 3u);
    EXPECT_EQ(raised[0].mFlag, &sBehindIdle);
    EXPECT_EQ(raised[0].mSubject, "driver call");
    EXPECT_EQ(raised[0].mNote, "3 times for 2.0 ms in all");
    EXPECT_EQ(raised[0].mWorst, 1.001);
    EXPECT_EQ(raised[1].mFlag, &sBehindDisk);
    EXPECT_EQ(raised[1].mSubject, "object cache");
    EXPECT_EQ(raised[1].mWorst, 1.5);
    EXPECT_EQ(raised[2].mFlag, &sOpenedAgain);
    EXPECT_EQ(raised[2].mSubject, "morrowind.esm");
    EXPECT_EQ(raised[2].mWorst, 17.0);
}
} // namespace
} // namespace Vitals
