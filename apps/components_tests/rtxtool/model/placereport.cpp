#include <chrono>
#include <cstdint>
#include <optional>
#include <string>

#include <gtest/gtest.h>

#include <apps/rtxtool/model/placefigures.hpp>
#include <apps/rtxtool/model/placereport.hpp>
#include <components/contentstore/store.hpp>
#include <components/platform/heap.hpp>
#include <components/platform/process.hpp>
#include <components/rtx/renderer/devicetraffic.hpp>
#include <components/rtx/renderer/missingresidents.hpp>
#include <components/rtx/renderer/residency.hpp>

namespace RtxTool
{
    namespace
    {
        /// A route flown short says so beside its crossings, and one that arrived says nothing.
        TEST(RtxPlaceReportTest, thePlaceSaysHowMuchOfARouteWasFlownOnlyWhereItEndedShort)
        {
            BenchPlace place;
            place.mView = "route";
            place.mFrames = 1;
            place.mWallSeconds = 1.0;
            place.mCrossings.add(true, 100.0);

            EXPECT_EQ(describePlace(place, FrameUse::Timed).find("of the route flown"), std::string::npos);

            place.mTravelled = 0.25;
            EXPECT_NE(describePlace(place, FrameUse::Timed).find("25% of the route flown"), std::string::npos);

            // **A camera that faced nothing says so**, and a place no frame of which answered says nothing of it.
            EXPECT_EQ(describePlace(place, FrameUse::Timed).find("primary rays"), std::string::npos);
            place.mHitPercentLeast = 0.0;
            EXPECT_NE(describePlace(place, FrameUse::Timed).find("  0.0% of primary rays hit at the least\n"),
                std::string::npos);

            // Only frames drawn to be timed are a measurement.
            EXPECT_EQ(describePlace(place, FrameUse::Timed).find("not a measurement"), std::string::npos);
            EXPECT_NE(describePlace(place, FrameUse::Filmed)
                          .find("  not a measurement: this command reads every frame back and writes it, "),
                std::string::npos);
            EXPECT_NE(describePlace(place, FrameUse::Looked)
                          .find("  not a measurement: this command draws its frames to look at them, "),
                std::string::npos);
        }

        /// A place whose textures stand smaller than their files says how many on the scene's line,
        /// and one drawn as its files are says nothing about it.
        TEST(RtxPlaceReportTest, thePlaceSaysHowManyTexturesStandSmallerOnlyWhereAnyDo)
        {
            BenchPlace place;
            place.mView = "town";
            place.mCell = "-3,-2";
            place.mFrames = 1;
            place.mWallSeconds = 1.0;
            place.mHeld.mScene.mTextureCount = 737;

            EXPECT_EQ(describePlace(place, FrameUse::Timed).find("smaller"), std::string::npos)
                << describePlace(place, FrameUse::Timed);

            place.mHeld.mScene.mReducedTextureCount = 212;
            EXPECT_NE(describePlace(place, FrameUse::Timed).find("737 textures, 0.0 MiB, 212 of them held smaller"),
                std::string::npos)
                << describePlace(place, FrameUse::Timed);
        }

        /// A name is written into the record as a JSON string, whatever it holds: a view, a cell,
        /// a suite and a process holding the card are all somebody else's text, and a quote left
        /// bare in one ended the record there.
        /// **The host's geometry as placed, resting and holes**: of 1,600,000 vertices reached 1,500,000 stand in runs,
        /// 300,000 of them resting, so 1.20 M placed and 0.10 M in holes; of 3,000,000 indices 2,400,000 stand, 600,000
        /// resting: 1.80 M placed, 0.60 M in holes. The geometry's 52 MiB beside them.
        TEST(RtxPlaceReportTest, theHostLineSaysTheGeometryAsPlacedRestingAndHoles)
        {
            constexpr std::uint64_t sMiB = std::uint64_t{ 1 } << 20;
            const Rtx::ContentMemory content{ .mVertexEnd = 1'600'000,
                .mVerticesUsed = 1'500'000,
                .mIndexEnd = 3'000'000,
                .mIndicesUsed = 2'400'000,
                .mRestingVertices = 300'000,
                .mRestingIndices = 600'000,
                .mGeometryBytes = 52 * sMiB,
                .mReader = Rtx::ReaderMemory{ .mLentModels = 3,
                    .mSpareModels = 4,
                    .mFiledModels = 5,
                    .mLentBytes = 2 * sMiB,
                    .mSpareBytes = 6 * sMiB,
                    .mFiledBytes = 1 * sMiB,
                    .mLentContentBytes = 3 * sMiB / 2,
                    .mFiledContentBytes = sMiB / 4 },
                .mRing = {} };
            const std::string line = describeHostHeld(content);
            EXPECT_EQ(line.substr(0, line.find("   reader")),
                "  host  vertices 1.20 M placed, 0.30 M resting, 0.10 M in holes of 1.60 M reached   indices 1.80 M, "
                "0.60 M, 0.60 M of 3.00 M   geometry 52.0 MiB")
                << line;
            // The reader's room beside what its lent and filed models fill of it.
            EXPECT_NE(line.find("   reader 2.0 MiB lent in 3 models holding 1.5, 6.0 MiB spare in 4, 1.0 MiB filed "
                                "unlent in 5 holding 0.2\n"),
                std::string::npos)
                << line;
        }

        /// **The texel asks by why, with their bytes**, and nothing where no header was asked.
        TEST(RtxPlaceReportTest, theTexelLineSaysEveryAskByWhy)
        {
            constexpr std::uint64_t sMiB = std::uint64_t{ 1 } << 20;
            Rtx::TexelReads reads;
            EXPECT_EQ(describeTexelReads(reads), "") << "a renderer that asked no header";
            reads.mCounts = { 40, 2, 0 };
            reads.mBytes = { 120 * sMiB, 6 * sMiB, 0 };
            reads.mChainsFoundWhole = 17;
            reads.mCancelled = 5;
            EXPECT_EQ(describeTexelReads(reads),
                "  texels asked   file 40 (120.0 MiB)   partner 2 (6.0 MiB)   preparation 0 (0.0 MiB)   chains found "
                "whole 17   cancelled 5\n");
        }

        /// **The residency line says each figure at its most over a place's frames, the cap at its least, and what of
        /// the most held stood in no slot**: three frames. The first issues 30 operations and copies 4 MiB under a cap
        /// of 900 MiB with 5 stand-ins, 2 of them come and waiting for room, and holds 512 MiB, 500 of it in slots; the
        /// second issues 12 and uploads 16 MiB under 800 with 1 mesh missing and 6 textures deferred, each a
        /// stand-in drawn, and holds 256, 200 of it in slots; the
        /// third holds 512 again, 505 in slots. Held at the most on the first and the third, 12 and 7 MiB in no slot:
        /// 7, and the second's 56 is no figure of an arena at its fullest. And no line for a place that took none.
        TEST(RtxPlaceReportTest, theResidencyLineSaysEachFigureAtItsMost)
        {
            constexpr std::uint64_t sMiB = std::uint64_t{ 1 } << 20;
            ResidencyMost most;
            EXPECT_EQ(describeResidency(most), "");

            Rtx::ResidencyReport first;
            first.mOpsIssued = 30;
            first.mBytesUploaded = 2 * sMiB;
            first.mBytesCopied = 4 * sMiB;
            first.mCapBytes = 900 * sMiB;
            first.mSlots.mSlotsLive = 70;
            first.mSlots.mBytesHeld = 512 * sMiB;
            first.mSlots.mBytesInSlots = 500 * sMiB;
            Rtx::ResidencyReport second;
            second.mOpsIssued = 12;
            second.mBytesUploaded = 16 * sMiB;
            second.mBytesUploadedAgain = 6 * sMiB;
            second.mCapBytes = 800 * sMiB;
            second.mStarvedTextures = 2;
            second.mSlots.mSlotsRetiring = 6;
            second.mSlots.mBytesHeld = 256 * sMiB;
            second.mSlots.mBytesInSlots = 200 * sMiB;
            Rtx::ResidencyReport third;
            third.mBytesCopied = sMiB;
            third.mCapBytes = 900 * sMiB;
            third.mSlots.mBytesHeld = 512 * sMiB;
            third.mSlots.mBytesInSlots = 505 * sMiB;
            most.take(first, Rtx::SceneLack{ .mShown = { .mAsked = 3, .mArrived = 2 } });
            EXPECT_EQ(most.mBytesUnusedAtMost, 12 * sMiB);
            most.take(second, Rtx::SceneLack{ .mShown = { .mMeshes = 1 }, .mDeferredTextures = 6 });
            EXPECT_EQ(most.mBytesUnusedAtMost, 12 * sMiB) << "a frame that held less";
            most.take(third, Rtx::SceneLack{});
            EXPECT_EQ(most.mFrames, 3u);
            EXPECT_EQ(describeResidency(most),
                "  residency at most   ops 30   uploaded 16.0 MiB   copied 4.0 MiB   below want 0   stand-ins 6, 6 of "
                "them deferred   meshes missing 1   starved 2 textures 0 meshes   slots 70 live 6 retiring   held "
                "512.0 "
                "MiB, 7.0 of it in no slot, under a cap of 800.0 MiB at the least\n");
        }

        /// **The host line says what is anonymous, what of it is kept elsewhere and how, every resident page now and
        /// at the most, and the heap where it says**: 1000 + 200 = 1200 MiB, swapped out on one system and committed
        /// and not resident on the other, of 1100 MiB resident and 1300 at the most, and a heap of 300 MiB with 250 in
        /// use, 50 free, in no arena apart.
        TEST(RtxPlaceReportTest, theHostMemoryLineSaysTheAnonymousMemoryAndTheHeap)
        {
            constexpr std::uint64_t sMiB = std::uint64_t{ 1 } << 20;
            using Platform::Process::MemoryHeld;
            HostMemory host{ .mMemory = { .mAnonymousResident = 1000 * sMiB,
                                 .mAnonymousElsewhere = 200 * sMiB,
                                 .mElsewhereIs = MemoryHeld::Elsewhere::SwappedOut,
                                 .mResident = 1100 * sMiB,
                                 .mResidentMost = 1300 * sMiB },
                .mHeap = std::nullopt };
            EXPECT_EQ(describeHostMemory(host),
                "  the process held 1200.0 MiB of anonymous memory, 200.0 MiB of it swapped out, with 1100.0 MiB of "
                "every kind resident, 1300.0 at the most since it started\n");
            host.mMemory.mElsewhereIs = MemoryHeld::Elsewhere::CommittedNotResident;
            host.mHeap = Platform::HeapHeld{ .mTaken = 300 * sMiB, .mInUse = 250 * sMiB, .mArenas = {} };
            EXPECT_EQ(describeHostMemory(host),
                "  the process held 1200.0 MiB of anonymous memory, 200.0 MiB of it committed and not resident, with "
                "1100.0 MiB of every kind resident, 1300.0 at the most since it started; the heap took 300.0 MiB, 50.0 "
                "MiB of it free\n");
        }

        /// **What the process took over a span is its counts over the span's length**: 12 s lived on 9 + 9 s of
        /// processor kept 18 / 12 = 1.50 busy, 9 / 12 = 0.75 in the system, with 3 MiB read and 1 MiB written; and
        /// what a system tells apart is said where it does: 4 of the 50 faults on storage, 2 MiB of the reads from
        /// it and 0.5 MiB owed, 30 and 9 switches. A span of no length keeps no processor busy, and a system that
        /// counts no calls says none. **And the machine's
        /// line says what it stalled on and swapped, or nothing where every figure would read as nought**: 250 ms
        /// on storage alone is a line, and so is 500 us, which reads 0.001 s, or 13 pages swapped, 53248 bytes
        /// that read 0.1 MiB; 499 us and 12 pages, 49152 bytes, are none.
        TEST(RtxPlaceReportTest, whatTheProcessTookIsItsCountsOverTheSpansLength)
        {
            constexpr std::uint64_t sMiB = std::uint64_t{ 1 } << 20;
            using Platform::Process::MachineStalls;
            using Platform::Process::Usage;
            Usage spent{ .mLived = std::chrono::seconds(12),
                .mUser = std::chrono::seconds(9),
                .mSystem = std::chrono::seconds(9),
                .mFaults = 50,
                .mCalls
                = Usage::Calls{ .mReadCalls = 15, .mWriteCalls = 1, .mReadBytes = 3 * sMiB, .mWrittenBytes = sMiB } };
            EXPECT_EQ(describeSpent("  since the place before", spent),
                "  since the place before, over 12.0 s: the process kept 1.50 processors busy, 0.75 of them in the "
                "system, took 50 faults, read 3.0 MiB in 15 calls and wrote 1.0 MiB in 1 calls\n");

            spent.mMajorFaults = 4;
            spent.mStorage = Usage::Storage{ .mReadBytes = 2 * sMiB, .mWrittenBytes = sMiB / 2 };
            spent.mSwitches = Usage::Switches{ .mVoluntary = 30, .mInvoluntary = 9 };
            EXPECT_EQ(describeSpent("over the run", spent),
                "over the run, over 12.0 s: the process kept 1.50 processors busy, 0.75 of them in the system, took 50 "
                "faults, 4 of them waiting on storage, read 3.0 MiB in 15 calls, 2.0 MiB of it from storage and wrote "
                "1.0 MiB in 1 calls, 0.5 MiB owed to storage, and gave the processor up 30 times and lost it 9\n");

            // A system that counts no calls says none, and the storage's own traffic alone where it counts that.
            EXPECT_EQ(describeSpent("at once", Usage{ .mUser = std::chrono::seconds(1) }),
                "at once, over 0.0 s: the process kept 0.00 processors busy, 0.00 of them in the system, took 0 "
                "faults\n");
            EXPECT_EQ(describeSpent("at once",
                          Usage{ .mStorage = Usage::Storage{ .mReadBytes = 2 * sMiB, .mWrittenBytes = sMiB / 2 } }),
                "at once, over 0.0 s: the process kept 0.00 processors busy, 0.00 of them in the system, took 0 "
                "faults, read 2.0 MiB from storage and owed it 0.5 MiB\n");

            EXPECT_EQ(describeStalled("  the machine meanwhile", MachineStalls{}), "");
            EXPECT_EQ(describeStalled("the machine",
                          MachineStalls{ .mMemorySome = std::chrono::microseconds(499),
                              .mMemoryFull = std::chrono::microseconds(499),
                              .mStorageSome = std::chrono::microseconds(499),
                              .mStorageFull = std::chrono::microseconds(499),
                              .mSwappedInBytes = 12 * 4096,
                              .mSwappedOutBytes = 12 * 4096 }),
                "");
            EXPECT_EQ(describeStalled("the machine", MachineStalls{ .mMemoryFull = std::chrono::microseconds(500) }),
                "the machine stalled 0.000 s on memory, 0.001 of it every task, and 0.000 s on storage, 0.000 of it "
                "every task, and swapped 0.0 MiB in and 0.0 MiB out\n");
            EXPECT_EQ(describeStalled("the machine", MachineStalls{ .mSwappedOutBytes = 13 * 4096 }),
                "the machine stalled 0.000 s on memory, 0.000 of it every task, and 0.000 s on storage, 0.000 of it "
                "every task, and swapped 0.0 MiB in and 0.1 MiB out\n");
            EXPECT_EQ(describeStalled("  the machine meanwhile",
                          MachineStalls{ .mMemorySome = std::chrono::milliseconds(1500),
                              .mMemoryFull = std::chrono::milliseconds(500),
                              .mStorageSome = std::chrono::milliseconds(250),
                              .mStorageFull = std::chrono::milliseconds(10),
                              .mSwappedInBytes = 8 * sMiB,
                              .mSwappedOutBytes = 20 * sMiB }),
                "  the machine meanwhile stalled 1.500 s on memory, 0.500 of it every task, and 0.250 s on storage, "
                "0.010 of it every task, and swapped 8.0 MiB in and 20.0 MiB out\n");
            EXPECT_EQ(describeStalled("the machine", MachineStalls{ .mStorageSome = std::chrono::milliseconds(250) }),
                "the machine stalled 0.000 s on memory, 0.000 of it every task, and 0.250 s on storage, 0.000 of it "
                "every task, and swapped 0.0 MiB in and 0.0 MiB out\n");
        }

        /// **The ring by distance, what stands of what it holds**, only the distances holding a placement, the last
        /// one every cell past it.
        TEST(RtxPlaceReportTest, theRingLineSaysWhatStandsOfWhatIsHeldByDistance)
        {
            Rtx::RingStanding ring;
            EXPECT_EQ(describeRingStanding(ring), "");
            ring.mByDistance[1] = Rtx::RingDistance{ .mPlacements = 900,
                .mPlacementsStanding = 850,
                .mMeshes = 300,
                .mMeshesStanding = 290,
                .mVertices = 1'200'000,
                .mVerticesStanding = 1'150'000 };
            ring.mByDistance[Rtx::sRingDistances - 1] = Rtx::RingDistance{ .mPlacements = 40,
                .mPlacementsStanding = 2,
                .mMeshes = 30,
                .mMeshesStanding = 1,
                .mVertices = 90'000,
                .mVerticesStanding = 10'000 };
            EXPECT_EQ(describeRingStanding(ring),
                "  ring  standing of held by distance   1: placements 850 of 900, meshes 290 of 300, 1.15 of 1.20 M "
                "vertices   15 and past: placements 2 of 40, meshes 1 of 30, 0.01 of 0.09 M vertices\n");
        }

        /// **The game's cell stores**, and nothing where the game holds no cell.
        TEST(RtxPlaceReportTest, theGameLineSaysTheCellStores)
        {
            EXPECT_EQ(describeGameHeld(GameHeld{}), "");
            EXPECT_EQ(describeGameHeld(GameHeld{ .mLoadedCells = 412, .mPreloadedCells = 9 }),
                "  game  cell stores 412 loaded, 9 preloaded\n");
        }

        /// **What crossed to the device over a span is residency's work in all and the bytes staged**, the bytes in
        /// MiB: 42 operations over 2 frames, 18 MiB uploaded with 6 of them a level that had stood, 5 copied, 9000
        /// triangles built and 3 structures copied tight, 1 block refused, 2 drains given up and 4 frames waiting; 7
        /// MiB staged for buffers, 20 for images and 1.5 read back. Nothing where nothing crossed and no frame closed,
        /// and a line for bytes staged in a span that closed none. **And the store's line is its reads and writes**,
        /// nothing where it was asked nothing.
        TEST(RtxPlaceReportTest, whatCrossedToTheDeviceIsResidencysWorkAndTheBytesStaged)
        {
            constexpr std::uint64_t sMiB = std::uint64_t{ 1 } << 20;
            EXPECT_EQ(describeTraffic("  to the device", Rtx::ResidencyTotals{}, Rtx::DeviceTraffic{}), "");
            EXPECT_EQ(
                describeTraffic("  to the device", Rtx::ResidencyTotals{}, Rtx::DeviceTraffic{ .mImageBytes = sMiB }),
                "  to the device over 0 frames: residency issued 0 ops, uploaded 0.0 MiB, 0.0 of it a level that had "
                "stood, copied 0.0 MiB, built 0 triangles and copied 0 structures tight, with 0 blocks refused and 0 "
                "drains given up, 0 frames waiting on another scene; the host staged 0.0 MiB for buffers and 1.0 MiB "
                "for images, and read back 0.0 MiB\n");
            EXPECT_EQ(describeTraffic("  to the device",
                          Rtx::ResidencyTotals{ .mFrames = 2,
                              .mOpsIssued = 42,
                              .mBytesUploaded = 18 * sMiB,
                              .mBytesUploadedAgain = 6 * sMiB,
                              .mBytesCopied = 5 * sMiB,
                              .mTrianglesBuilt = 9000,
                              .mTightCopies = 3,
                              .mBlocksRefused = 1,
                              .mDrainsAbandoned = 2,
                              .mDrainWaitFrames = 4 },
                          Rtx::DeviceTraffic{
                              .mBufferBytes = 7 * sMiB, .mImageBytes = 20 * sMiB, .mReadBackBytes = sMiB + sMiB / 2 }),
                "  to the device over 2 frames: residency issued 42 ops, uploaded 18.0 MiB, 6.0 of it a level that had "
                "stood, copied 5.0 MiB, built 9000 triangles and copied 3 structures tight, with 1 blocks refused and "
                "2 drains given up, 4 frames waiting on another scene; the host staged 7.0 MiB for buffers and 20.0 "
                "MiB for images, and read back 1.5 MiB\n");

            EXPECT_EQ(describeStore("  the content store", ContentStore::Stats{}), "");
            EXPECT_EQ(describeStore("  the content store",
                          ContentStore::Stats{ .mFound = 12,
                              .mReadBytes = 3 * sMiB,
                              .mMissed = 4,
                              .mRefused = 1,
                              .mWritten = 5,
                              .mWrittenBytes = 2 * sMiB,
                              .mDropped = 6 }),
                "  the content store found 12 entries and read 3.0 MiB of them, missed 4, wrote 5 of 2.0 MiB, dropped "
                "6 and refused 1\n");
        }
    }
}
