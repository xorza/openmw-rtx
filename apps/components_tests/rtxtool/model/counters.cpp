#include <chrono>
#include <cstdint>
#include <optional>

#include <gtest/gtest.h>

#include <apps/rtxtool/instruments/resourcecaches.hpp>
#include <apps/rtxtool/model/counters.hpp>
#include <components/contentstore/store.hpp>
#include <components/platform/process.hpp>
#include <components/rtx/preprocess/passkit/texelreads.hpp>
#include <components/rtx/renderer/devicetraffic.hpp>
#include <components/rtx/residency/residency.hpp>

namespace RtxTool
{
    namespace
    {
        using Platform::Process::MachineStalls;
        using Platform::Process::Usage;

        /// A reading with every kind of count in it, each a different number.
        Counters readingOf(const std::uint32_t scale)
        {
            // The counts are 64 bits wide, the texel reads' own 32.
            const std::uint64_t wide = scale;
            Counters counted;
            counted.mProcess = Usage{ .mLived = std::chrono::seconds(10 * wide),
                .mFaults = 100 * wide,
                .mCalls = Usage::Calls{ .mReadCalls = 3 * wide, .mReadBytes = 4096 * wide },
                .mMajorFaults = 2 * wide,
                .mStorage = Usage::Storage{ .mReadBytes = 1024 * wide },
                .mSwitches = Usage::Switches{ .mVoluntary = 7 * wide } };
            counted.mMachine = MachineStalls{ .mMemorySome = std::chrono::milliseconds(300 * wide) };
            counted.mCompactionStalls = 31 * wide;
            counted.mTexelReads.mCounts = { 5 * scale, 6 * scale, 7 * scale };
            counted.mTexelReads.mBytes = { 50 * wide, 60 * wide, 70 * wide };
            counted.mTexelReads.mChainsFoundWhole = 8 * scale;
            counted.mTexelReads.mCancelled = 9 * scale;
            counted.mResidency = Rtx::ResidencyTotals{ .mFrames = 11 * wide, .mBytesUploaded = 12 * wide };
            counted.mDevice = Rtx::DeviceTraffic{
                .mBufferBytes = 13 * wide, .mImageBytes = 14 * wide, .mReadBackBytes = 15 * wide
            };
            counted.mStore = ContentStore::Stats{ .mFound = 16 * wide,
                .mReadBytes = 17 * wide,
                .mMissed = 18 * wide,
                .mHeld = 19 * wide,
                .mUnheld = 20 * wide,
                .mRefused = 21 * wide,
                .mAdopted = 29 * wide,
                .mWritten = 22 * wide,
                .mWrittenBytes = 23 * wide,
                .mDropped = 24 * wide,
                .mSuperseded = 25 * wide,
                .mStale = 26 * wide,
                .mOutdated = 27 * wide };
            counted.mCaches.mStarvedLooks = 28 * wide;
            return counted;
        }

        /// **What was spent between two readings is each count's difference**: a reading three times the first leaves
        /// twice the first, in every kind of count there is. **And the first place's is taken from the program's
        /// start**, where every count the process owns is nought and stated, so the reading stands whole, and the
        /// machine's is the one handed in: 300 - 100 ms stalled and 31 - 11 compactions, since a machine counts from
        /// its own start.
        TEST(RtxCountersTest, whatWasSpentIsEachCountsDifference)
        {
            const Counters spent = readingOf(3).since(readingOf(1));
            const Counters twice = readingOf(2);
            EXPECT_EQ(spent.mProcess, twice.mProcess);
            EXPECT_EQ(spent.mMachine, twice.mMachine);
            EXPECT_EQ(spent.mCompactionStalls, twice.mCompactionStalls);
            EXPECT_EQ(spent.mTexelReads, twice.mTexelReads);
            EXPECT_EQ(spent.mResidency, twice.mResidency);
            EXPECT_EQ(spent.mDevice, twice.mDevice);
            EXPECT_EQ(spent.mStore, twice.mStore);
            EXPECT_EQ(spent.mCaches, twice.mCaches);

            const Counters first = readingOf(1);
            const Counters fromStart
                = first.since(Counters::atStart(MachineStalls{ .mMemorySome = std::chrono::milliseconds(100) }, 11));
            EXPECT_EQ(fromStart.mCompactionStalls, std::optional<std::uint64_t>(20)) << "31 less the 11 before the run";
            EXPECT_EQ(fromStart.mProcess, first.mProcess);
            EXPECT_EQ(fromStart.mMachine, (MachineStalls{ .mMemorySome = std::chrono::milliseconds(200) }));
            EXPECT_EQ(fromStart.mStore, first.mStore);
            EXPECT_EQ(fromStart.mDevice, first.mDevice);
        }

        /// **What either reading leaves unsaid is not spent**, rather than read as nought: a system that says no
        /// process, a machine not read as the run began, a renderer with no store; and the counts every reading has
        /// are still differenced.
        TEST(RtxCountersTest, whatEitherReadingLeavesUnsaidIsNotSpent)
        {
            Counters later = readingOf(3);
            Counters earlier = readingOf(1);
            later.mProcess.reset();
            earlier.mStore.reset();
            const Counters spent = later.since(earlier);
            EXPECT_FALSE(spent.mProcess.has_value());
            EXPECT_FALSE(spent.mStore.has_value());
            EXPECT_EQ(spent.mMachine, readingOf(2).mMachine);
            EXPECT_EQ(spent.mDevice, readingOf(2).mDevice);

            EXPECT_FALSE(readingOf(1).since(Counters::atStart(std::nullopt, std::nullopt)).mMachine.has_value());
            EXPECT_FALSE(
                readingOf(1).since(Counters::atStart(std::nullopt, std::nullopt)).mCompactionStalls.has_value());
        }
    }
}
