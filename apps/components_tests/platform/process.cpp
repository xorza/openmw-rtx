#include <chrono>
#include <cstddef>
#include <filesystem>
#include <optional>
#include <span>
#include <string>

#include <gtest/gtest.h>

#include <apps/components_tests/rtx/support/bound.hpp>
#include <components/platform/process.hpp>
#include <components/platform/thread.hpp>
#include <components/platform/wholefile.hpp>
#include <components/testing/util.hpp>

namespace
{
    using Platform::Process::MachineStalls;
    using Platform::Process::Usage;

    /// **What a process took between two readings is each count's difference**, and what only one of the two tells
    /// apart is nothing: 12 - 8 s lived on 9 - 6 and 5 - 2 s of processor, 90 - 40 faults, 7 - 2 of them major,
    /// 20 - 5 and 7 - 6 calls moving 500 - 200 and 400 - 300 bytes, 64 - 16 and 48 - 40 of them the storage's, and
    /// 30 - 10 and 9 - 4 switches.
    TEST(RtxPlatformProcessTest, whatAProcessTookBetweenTwoReadingsIsEachCountsDifference)
    {
        constexpr Usage earlier{ .mLived = std::chrono::seconds(8),
            .mUser = std::chrono::seconds(6),
            .mSystem = std::chrono::seconds(2),
            .mFaults = 40,
            .mCalls = Usage::Calls{ .mReadCalls = 5, .mWriteCalls = 6, .mReadBytes = 200, .mWrittenBytes = 300 },
            .mMajorFaults = 2,
            .mStorage = Usage::Storage{ .mReadBytes = 16, .mWrittenBytes = 40 },
            .mSwitches = Usage::Switches{ .mVoluntary = 10, .mInvoluntary = 4 } };
        constexpr Usage later{ .mLived = std::chrono::seconds(12),
            .mUser = std::chrono::seconds(9),
            .mSystem = std::chrono::seconds(5),
            .mFaults = 90,
            .mCalls = Usage::Calls{ .mReadCalls = 20, .mWriteCalls = 7, .mReadBytes = 500, .mWrittenBytes = 400 },
            .mMajorFaults = 7,
            .mStorage = Usage::Storage{ .mReadBytes = 64, .mWrittenBytes = 48 },
            .mSwitches = Usage::Switches{ .mVoluntary = 30, .mInvoluntary = 9 } };
        constexpr Usage spent = later.since(earlier);
        EXPECT_EQ(spent,
            (Usage{ .mLived = std::chrono::seconds(4),
                .mUser = std::chrono::seconds(3),
                .mSystem = std::chrono::seconds(3),
                .mFaults = 50,
                .mCalls = Usage::Calls{ .mReadCalls = 15, .mWriteCalls = 1, .mReadBytes = 300, .mWrittenBytes = 100 },
                .mMajorFaults = 5,
                .mStorage = Usage::Storage{ .mReadBytes = 48, .mWrittenBytes = 8 },
                .mSwitches = Usage::Switches{ .mVoluntary = 20, .mInvoluntary = 5 } }));

        Usage coarse = earlier;
        coarse.mCalls.reset();
        coarse.mMajorFaults.reset();
        coarse.mStorage.reset();
        coarse.mSwitches.reset();
        const Usage fromCoarse = later.since(coarse);
        EXPECT_EQ(fromCoarse.mFaults, 50u);
        EXPECT_EQ(fromCoarse.mCalls, std::nullopt);
        EXPECT_EQ(fromCoarse.mMajorFaults, std::nullopt);
        EXPECT_EQ(fromCoarse.mStorage, std::nullopt);
        EXPECT_EQ(fromCoarse.mSwitches, std::nullopt);

        constexpr MachineStalls before{ .mMemorySome = std::chrono::seconds(1),
            .mMemoryFull = std::chrono::milliseconds(250),
            .mStorageSome = std::chrono::milliseconds(100),
            .mStorageFull = std::chrono::milliseconds(10),
            .mSwappedInBytes = 4096,
            .mSwappedOutBytes = 8192 };
        constexpr MachineStalls after{ .mMemorySome = std::chrono::milliseconds(2500),
            .mMemoryFull = std::chrono::milliseconds(750),
            .mStorageSome = std::chrono::milliseconds(400),
            .mStorageFull = std::chrono::milliseconds(60),
            .mSwappedInBytes = 12288,
            .mSwappedOutBytes = 40960 };
        EXPECT_EQ(after.since(before),
            (MachineStalls{ .mMemorySome = std::chrono::milliseconds(1500),
                .mMemoryFull = std::chrono::milliseconds(500),
                .mStorageSome = std::chrono::milliseconds(300),
                .mStorageFull = std::chrono::milliseconds(50),
                .mSwappedInBytes = 8192,
                .mSwappedOutBytes = 32768 }));
    }

    /// **The system's own reading grows by what the process does between two of them**: a megabyte written through
    /// its calls and read back is at least a megabyte each way in at least a call each, and 60 ms of processor
    /// burned on this thread is at least 40 ms of the process's two times together, a system's tick of some 16 ms
    /// between the two counts; and no count runs back. **Burned by the thread's own count of the processor**
    /// (`cpuTimeOfThisThread`), which is a share of the process's whatever runs beside the test: `std::clock` is
    /// the wall's on Windows, where 60 ms of it beside other tests was 31.25 ms of processor.
    TEST(RtxPlatformProcessTest, whatTheProcessTookGrowsByWhatItDoesBetweenTwoReadings)
    {
        const std::optional<Usage> before = Platform::Process::usage();
        ASSERT_TRUE(before.has_value());
        EXPECT_GT(before->mLived, std::chrono::nanoseconds(0));

        constexpr std::size_t sBytes = std::size_t{ 1 } << 20;
        const std::filesystem::path path = TestingOpenMW::currentTestDirPath() / "megabyte.bin";
        const std::string written(sBytes, 'x');
        ASSERT_TRUE(Platform::writeWhole(path, std::as_bytes(std::span(written)), Platform::Durability::Whole).isOk());
        std::string read;
        ASSERT_TRUE(Platform::readWhole(path, read, Platform::sUnbounded).isOk());
        ASSERT_EQ(read.size(), sBytes);

        const Rtx::Testing::WaitBound bound(std::chrono::seconds(10));
        const std::chrono::nanoseconds started = Platform::cpuTimeOfThisThread();
        while (Platform::cpuTimeOfThisThread() - started < std::chrono::milliseconds(60))
            ASSERT_FALSE(bound.passed()) << "ten seconds gave this thread no 60 ms of a processor";

        const std::optional<Usage> after = Platform::Process::usage();
        ASSERT_TRUE(after.has_value());
        const Usage spent = after->since(*before);
        ASSERT_TRUE(spent.mCalls.has_value());
        EXPECT_GE(spent.mCalls->mWrittenBytes, sBytes);
        EXPECT_GE(spent.mCalls->mReadBytes, sBytes);
        EXPECT_GE(spent.mCalls->mWriteCalls, 1u);
        EXPECT_GE(spent.mCalls->mReadCalls, 1u);
        EXPECT_GE(spent.mUser + spent.mSystem, std::chrono::milliseconds(40));
        EXPECT_GE(spent.mLived, std::chrono::milliseconds(40));
        EXPECT_GE(after->mFaults, before->mFaults);
    }
}
