#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <ios>
#include <optional>
#include <span>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

#include <gtest/gtest.h>

#include <apps/rtxtool/instruments/png.hpp>
#include <apps/rtxtool/model/benchrun.hpp>
#include <apps/rtxtool/model/counters.hpp>
#include <apps/rtxtool/model/exitstatus.hpp>
#include <apps/rtxtool/model/frameuse.hpp>
#include <apps/rtxtool/model/pictureshelf.hpp>
#include <apps/rtxtool/model/placefigures.hpp>
#include <apps/rtxtool/model/premises.hpp>
#include <apps/rtxtool/model/runrecord.hpp>
#include <components/files/conversion.hpp>
#include <components/platform/heap.hpp>
#include <components/platform/process.hpp>
#include <components/rtx/common/asserts.hpp>
#include <components/rtx/options/frameextents.hpp>
#include <components/rtx/renderer/framedigest.hpp>
#include <components/rtx/renderer/framereport.hpp>
#include <components/rtx/world/weather.hpp>
#include <components/testing/util.hpp>

namespace RtxTool
{
    namespace
    {
        /// Two parts of one run answer the worse of their two statuses, whichever is asked first: a refusal over a
        /// failure over a difference over a pass.
        TEST(RtxExitStatusTest, twoPartsOfARunAnswerTheWorse)
        {
            constexpr std::array sBestFirst{ ExitStatus::Passed, ExitStatus::Differed, ExitStatus::Failed,
                ExitStatus::Refused };
            for (std::size_t a = 0; a < sBestFirst.size(); ++a)
                for (std::size_t b = 0; b < sBestFirst.size(); ++b)
                    EXPECT_EQ(worseOf(sBestFirst[a], sBestFirst[b]), sBestFirst[std::max(a, b)]) << a << ' ' << b;

            // The codes a driver reads: 0 passed, 1 failed, 2 a usage error, 3 differed.
            EXPECT_EQ(codeOf(ExitStatus::Passed), 0);
            EXPECT_EQ(codeOf(ExitStatus::Failed), 1);
            EXPECT_EQ(codeOf(ExitStatus::Refused), 2);
            EXPECT_EQ(codeOf(ExitStatus::Differed), 3);
        }

        /// **The result carries what the run kept**: the pictures where the request kept them, and the extents the
        /// renderer made where one was made; a run that keeps none hands back an empty shelf.
        TEST(RtxRunRecordTest, theResultCarriesThePicturesKeptAndTheExtentsTraced)
        {
            const std::filesystem::path file = "place.png";
            const std::array<std::uint8_t, 4> pixel{ 1, 2, 3, 255 };

            SessionRequest keeping;
            keeping.mKeepsPictures = true;
            RunRecord kept;
            kept.begin(keeping, Counters{});
            ASSERT_NE(kept.getShelf(), nullptr);
            kept.getShelf()->keep(file, 1, 1, pixel);
            const Rtx::FrameExtents made{
                .mRenderWidth = 638, .mRenderHeight = 359, .mOutputWidth = 957, .mOutputHeight = 539
            };
            kept.noteTraced(made);
            const SessionResult result = kept.conclude(nullptr);
            const PngImage* const found = result.mShelf.find(file);
            ASSERT_NE(found, nullptr);
            EXPECT_EQ(found->getWidth(), 1u);
            ASSERT_TRUE(result.mTraced.has_value());
            EXPECT_EQ(result.mTraced->mRenderWidth, 638u);
            EXPECT_EQ(result.mTraced->mOutputHeight, 539u);

            RunRecord unkept;
            unkept.begin(SessionRequest{}, Counters{});
            EXPECT_EQ(unkept.getShelf(), nullptr);
            const SessionResult none = unkept.conclude(nullptr);
            EXPECT_EQ(none.mShelf.find(file), nullptr);
            EXPECT_FALSE(none.mTraced.has_value()) << "no renderer was made";
        }

        /// **A run's status tells "differed" from "failed"**: a run that only differed from its
        /// reference answers differed, one that failed answers failed whatever else differed, and
        /// a failed check is a failure, but for a run that watches for findings, whose table judges it.
        TEST(RtxRunRecordTest, aRunThatDifferedIsToldApartFromOneThatFailed)
        {
            EXPECT_EQ(RunRecord().conclude(nullptr).mExitStatus, ExitStatus::Passed);

            RunRecord differed;
            differed.differ();
            EXPECT_EQ(differed.conclude(nullptr).mExitStatus, ExitStatus::Differed);

            RunRecord both;
            both.differ();
            both.fail();
            EXPECT_EQ(both.conclude(nullptr).mExitStatus, ExitStatus::Failed);
            RunRecord bothAfter;
            bothAfter.fail();
            bothAfter.differ();
            EXPECT_EQ(bothAfter.conclude(nullptr).mExitStatus, ExitStatus::Failed) << "whichever came first";

            RunRecord checked;
            checked.checked(Check::Finite, true);
            EXPECT_EQ(checked.conclude(nullptr).mExitStatus, ExitStatus::Passed);
            EXPECT_TRUE(checked.takeFailedChecks().empty());
            checked.checked(Check::GroundStands, false);
            checked.checked(Check::Finite, false);
            EXPECT_EQ(checked.conclude(nullptr).mExitStatus, ExitStatus::Failed);
            EXPECT_EQ(checked.takeFailedChecks(), (std::vector<Check>{ Check::GroundStands, Check::Finite }));
            EXPECT_TRUE(checked.takeFailedChecks().empty()) << "taken once";

            // A tour's failed check is one of its findings, which the content may be known to meet.
            SessionRequest touring;
            touring.mWatching = SessionRequest::Watching{};
            RunRecord watched;
            watched.begin(touring, Counters{});
            watched.checked(Check::TexturesReadable, false);
            EXPECT_EQ(watched.conclude(nullptr).mExitStatus, ExitStatus::Passed) << "the record judged a finding";
            EXPECT_EQ(watched.takeFailedChecks(), (std::vector<Check>{ Check::TexturesReadable }));

            // **A stop passed over fails the run where somebody named it**, and not where it came of every view.
            RunRecord passed;
            passed.skip(Stop{ .mPlace = { .mName = "mournhold-arrival" }, .mWhenAbsent = WhenAbsent::Skips },
                R"(no interior is called "Mournhold, Royal Palace: Reception Area")");
            EXPECT_EQ(passed.conclude(nullptr).mExitStatus, ExitStatus::Passed);
            EXPECT_EQ(passed.conclude(nullptr).mPassedOver, (std::vector<std::string>{ "mournhold-arrival" }));
            EXPECT_EQ(passed.getReport(),
                "\nmournhold-arrival: passed over, no interior is called \"Mournhold, Royal Palace: Reception Area\", "
                "which a run of every view does not fail on\n");
            passed.skip(Stop{ .mPlace = { .mName = "mournhold-palace" } }, "no interior is called \"Mournhold\"");
            EXPECT_EQ(passed.conclude(nullptr).mExitStatus, ExitStatus::Failed)
                << "a named stop's absence fails the run";
            EXPECT_EQ(passed.conclude(nullptr).mPassedOver,
                (std::vector<std::string>{ "mournhold-arrival", "mournhold-palace" }))
                << "passed over whether or not the run fails for it, in the order met";
            EXPECT_TRUE(
                passed.getReport().ends_with("\nmournhold-palace: passed over, no interior is called \"Mournhold\"\n"));
        }

        /// A record's file whole.
        std::string textOf(const std::filesystem::path& path)
        {
            std::ostringstream read;
            read << std::ifstream(path).rdbuf();
            return read.str();
        }

        /// **A run takes its premises from its request as it begins, from its stops where they are known, and the pages
        /// it stood on at its first place**, and both its report and its record open with them (`describeHeader`,
        /// `recordHeaderLine`): two records that were not one run twice then cannot be read as an A/B, and a table a
        /// command took while it looked at its frames says so.
        TEST(RtxRunRecordTest, theReportAndTheRecordOpenWithWhatTheRunStoodUnder)
        {
            Stop turning;
            turning.mSchedule.mTurnThrough = { Rtx::Weather::Rain };
            turning.mActions.mHash = true;

            SessionRequest request;
            request.mStops = { turning };
            const std::filesystem::path json = TestingOpenMW::currentTestDirPath() / "premises.jsonl";
            std::get<Flies>(request.mPurpose).mFiles.mJson = json;
            request.mSuite = "near";
            request.mUse = FrameUse::Filmed;
            request.mIdentity.mBuild = "OpenMW-RTX 1.0";
            request.mIdentity.mContent = { "Morrowind.esm" };
            request.mSetup.mRun.mProfile.mGamma = 2.2f;
            request.mStep = 0.0625f;
            request.mPlayed = true;

            RunRecord record;
            record.begin(request, Counters{});
            BenchHeader& header = record.getHeader();
            EXPECT_EQ(header.mSuite, "near");
            EXPECT_EQ(header.mAsserts, Rtx::sAssertsOn);
            EXPECT_EQ(header.mUse, FrameUse::Filmed);
            EXPECT_EQ(header.mIdentity.mBuild, "OpenMW-RTX 1.0");
            EXPECT_EQ(header.mIdentity.mContent, std::vector<std::string>{ "Morrowind.esm" });
            EXPECT_EQ(header.mSetup.mRun.mProfile.mGamma, 2.2f);
            EXPECT_EQ(header.mStep, std::optional<float>(0.0625f));
            EXPECT_TRUE(header.mPlayed);
            EXPECT_EQ(header.mSession, Platform::Process::desktopSession()) << "this process's own";
            EXPECT_FALSE(header.mKeepsFrames) << "what the stops say is taken with the stops";
            EXPECT_FALSE(header.mTurnsWeather);
            record.expect(request.mStops, request);
            EXPECT_TRUE(header.mKeepsFrames);
            EXPECT_TRUE(header.mTurnsWeather);

            // **A film keeps every frame as well**, though it hashes none.
            Stop take;
            take.mActions.mFilm = Actions::Film{};
            record.expect(std::span(&take, 1), request);
            EXPECT_TRUE(header.mKeepsFrames);
            record.expect(std::vector<Stop>(1), request);
            EXPECT_FALSE(header.mKeepsFrames);

            BenchPlace place;
            place.mView = "seyda-neen";
            record.add(place);
            EXPECT_TRUE(record.getReport().starts_with(describeHeader(header) + "\nseyda-neen\n"))
                << record.getReport();
            EXPECT_NE(
                record.getReport().find("  not a measurement: this command reads every frame back"), std::string::npos);
            // This process's own share, read as the first place is added, or nothing where the system does not say.
            if (const std::optional<float>& share = header.mHugePageShare; share.has_value())
            {
                EXPECT_GE(*share, 0.0f);
                EXPECT_LE(*share, 1.0f);
            }
            EXPECT_EQ(record.getReport().find("since the program started"), std::string::npos)
                << "a place that counted nothing";

            record.finish(request);
            EXPECT_TRUE(textOf(json).starts_with(recordHeaderLine(header))) << textOf(json);
            EXPECT_EQ(record.getReport().find("the device held"), std::string::npos) << "a renderer that said nothing";
            EXPECT_EQ(record.getReport().find("the process"), std::string::npos) << "a system that said nothing";
            EXPECT_EQ(record.getReport().find("the machine"), std::string::npos);
            EXPECT_EQ(record.getReport().find("the kernel compacted"), std::string::npos);
        }

        /// **What a place spent is its counts' difference from the place before's, the first's from the run's
        /// beginning, and the run's from there to its end.**
        TEST(RtxRunRecordTest, whatAPlaceSpentIsCountedFromThePlaceBefore)
        {
            constexpr std::uint64_t sMiB = std::uint64_t{ 1 } << 20;
            using Platform::Process::MachineStalls;
            using Platform::Process::Usage;
            SessionRequest request;
            const std::filesystem::path file = TestingOpenMW::currentTestDirPath() / "spent.jsonl";
            std::get<Flies>(request.mPurpose).mFiles.mJson = file;

            // The machine had stalled 100 ms on memory and compacted it 5 times as the run began, which is no stop's.
            RunRecord record;
            record.begin(request, Counters::atStart(MachineStalls{ .mMemorySome = std::chrono::milliseconds(100) }, 5));

            BenchPlace place;
            place.mView = "seyda-neen";
            place.mCounted.mMachine = Platform::Process::MachineStalls{ .mMemorySome = std::chrono::milliseconds(500),
                .mSwappedOutBytes = 2 * (std::uint64_t{ 1 } << 20) };
            record.add(place);
            EXPECT_NE(record.getReport().find(
                          "  since the program started:\n  the machine meanwhile stalled 0.400 s on memory, 0.000 of "
                          "it every task, and 0.000 s on storage, 0.000 of it every task, and swapped 0.0 MiB in and "
                          "2.0 MiB out\n"),
                std::string::npos)
                << record.getReport();

            BenchPlace balmora;
            balmora.mView = "balmora";
            BenchPlace vivec;
            vivec.mView = "vivec";
            // **What the run took is the last place's reading, from the program's start**: 40 s lived with 30 + 10
            // = 40 s of processor is 1.00 of them busy, 10 / 40 = 0.25 in the system; and vivec's own share is its
            // difference from balmora's: 40 - 30 = 10 s, (30 - 21) + (10 - 9) = 10 s of processor, 1.00 and 0.10,
            // 500 - 200 faults, 3 - 1 of them on storage, 64 - 16 MiB read in 70 - 30 calls, 24 - 8 from storage,
            // 6 - 2 MiB written in 9 - 4 calls, 5 - 1 owed, 80 - 50 and 12 - 5 switches; the machine stalled
            // 2.5 - 1 s on memory, 0.75 - 0.25 of it whole, 0.4 - 0.1 s on storage, 0.05 of it whole, and swapped
            // 12 - 4 MiB in and 30 - 10 out, with 25 - 10 asks of the navigator's tiles and 7 - 2 looks finding every
            // cache in use. Balmora follows seyda-neen, which read the machine alone: 1 - 0.5 s on memory and 10 - 2
            // MiB out, and no line of the process. And over the run the machine stalled from the run's beginning to
            // vivec's end: 2.5 - 0.1 s on memory, 30 MiB out, and the caches were asked from the program's start.
            balmora.mCounted.mProcess = Usage{ .mLived = std::chrono::seconds(30),
                .mUser = std::chrono::seconds(21),
                .mSystem = std::chrono::seconds(9),
                .mFaults = 200,
                .mCalls = Usage::Calls{ .mReadCalls = 30,
                    .mWriteCalls = 4,
                    .mReadBytes = 16 * sMiB,
                    .mWrittenBytes = 2 * sMiB },
                .mMajorFaults = 1,
                .mStorage = Usage::Storage{ .mReadBytes = 8 * sMiB, .mWrittenBytes = sMiB },
                .mSwitches = Usage::Switches{ .mVoluntary = 50, .mInvoluntary = 5 } };
            vivec.mCounted.mProcess = Usage{ .mLived = std::chrono::seconds(40),
                .mUser = std::chrono::seconds(30),
                .mSystem = std::chrono::seconds(10),
                .mFaults = 500,
                .mCalls = Usage::Calls{ .mReadCalls = 70,
                    .mWriteCalls = 9,
                    .mReadBytes = 64 * sMiB,
                    .mWrittenBytes = 6 * sMiB },
                .mMajorFaults = 3,
                .mStorage = Usage::Storage{ .mReadBytes = 24 * sMiB, .mWrittenBytes = 5 * sMiB },
                .mSwitches = Usage::Switches{ .mVoluntary = 80, .mInvoluntary = 12 } };
            balmora.mCounted.mMachine = MachineStalls{ .mMemorySome = std::chrono::seconds(1),
                .mMemoryFull = std::chrono::milliseconds(250),
                .mStorageSome = std::chrono::milliseconds(100),
                .mStorageFull = std::chrono::milliseconds(0),
                .mSwappedInBytes = 4 * sMiB,
                .mSwappedOutBytes = 10 * sMiB };
            vivec.mCounted.mMachine = MachineStalls{ .mMemorySome = std::chrono::milliseconds(2500),
                .mMemoryFull = std::chrono::milliseconds(750),
                .mStorageSome = std::chrono::milliseconds(400),
                .mStorageFull = std::chrono::milliseconds(50),
                .mSwappedInBytes = 12 * sMiB,
                .mSwappedOutBytes = 30 * sMiB };
            balmora.mCounted.mCaches = CacheAsks{ .mNavigatorAsks = 10, .mStarvedLooks = 2 };
            vivec.mCounted.mCaches = CacheAsks{ .mNavigatorAsks = 25, .mStarvedLooks = 7 };
            // The first place saw none of the kernel's compactions, and vivec three: 8 - 5 over the run.
            balmora.mCounted.mCompactionStalls = 5;
            vivec.mCounted.mCompactionStalls = 8;
            record.add(balmora);
            EXPECT_EQ(record.getReport().find("  since the place before, over"), std::string::npos)
                << "balmora follows a place with no reading of the process";
            EXPECT_NE(record.getReport().find(
                          "  since the place before:\n"
                          "  the machine meanwhile stalled 0.500 s on memory, 0.250 of it every task, and 0.100 s on "
                          "storage, 0.000 of it every task, and swapped 4.0 MiB in and 8.0 MiB out\n"),
                std::string::npos)
                << record.getReport();
            record.add(vivec);
            EXPECT_NE(
                record.getReport().find(
                    "  since the place before, over 10.0 s: the process kept 1.00 processors busy, 0.10 of them in "
                    "the system, took 300 faults, 2 of them waiting on storage, read 48.0 MiB in 40 calls, 16.0 MiB "
                    "of it from storage and wrote 4.0 MiB in 5 calls, 4.0 MiB owed to storage, and gave the processor "
                    "up 30 times and lost it 7\n"
                    "  the machine meanwhile stalled 1.500 s on memory, 0.500 of it every task, and 0.300 s on "
                    "storage, 0.050 of it every task, and swapped 8.0 MiB in and 20.0 MiB out\n"
                    "  caches  no cache loaded anything; the navigator's tiles 0 found of 15 asks, 0 read from their "
                    "store and 0 handed to it, holds 0.0 MiB in 0 used and 0 kept; together 0.0 MiB of a budget of "
                    "0.0 MiB, 5 looks for room finding all in use\n"),
                std::string::npos)
                << record.getReport();

            record.finish(request);
            EXPECT_NE(
                record.getReport().find(
                    "\nover the run, from the program's start, over 40.0 s: the process kept 1.00 processors busy, "
                    "0.25 of them in the system, took 500 faults, 3 of them waiting on storage, read 64.0 MiB in 70 "
                    "calls, 24.0 MiB of it from storage and wrote 6.0 MiB in 9 calls, 5.0 MiB owed to storage, and "
                    "gave the processor up 80 times and lost it 12\n"
                    "  the machine meanwhile stalled 2.400 s on memory, 0.750 of it every task, and 0.400 s on "
                    "storage, 0.050 of it every task, and swapped 12.0 MiB in and 30.0 MiB out\n"
                    "  caches  no cache loaded anything; the navigator's tiles 0 found of 25 asks, 0 read from their "
                    "store and 0 handed to it, holds 0.0 MiB in 0 used and 0 kept; together 0.0 MiB of a budget of "
                    "0.0 MiB, 7 looks for room finding all in use\n"),
                std::string::npos)
                << record.getReport();
            EXPECT_NE(
                record.getReport().find("\nthe kernel compacted memory 3 times during the run, "), std::string::npos)
                << record.getReport();

            // **The record writes what each place spent, never its counts**: vivec's its difference from balmora's.
            const std::string json = textOf(file);
            EXPECT_NE(json.find(R"("spent": {"process": {"livedSeconds": 10.000, "userSeconds": 9.000, )"
                                R"("systemSeconds": 1.000, "faults": 300, "majorFaults": 2, "readCalls": 40, )"),
                std::string::npos)
                << json;
            EXPECT_NE(json.find(R"("compactionStalls": 3, "texelReads": )"), std::string::npos) << json;

            // **A stall as the run's first place loaded is the run's**, though no place stood before it.
            RunRecord one;
            one.begin(SessionRequest{}, Counters::atStart(std::nullopt, 5));
            one.add(balmora);
            one.finish(SessionRequest{});
            EXPECT_EQ(one.getReport().find("the kernel compacted"), std::string::npos);
            RunRecord stalled;
            stalled.begin(SessionRequest{}, Counters::atStart(std::nullopt, 4));
            stalled.add(balmora);
            stalled.finish(SessionRequest{});
            EXPECT_NE(
                stalled.getReport().find("\nthe kernel compacted memory 1 times during the run, "), std::string::npos)
                << stalled.getReport();
        }

        /// **A run says each figure a stop's end measured at its peak, with the stop that found it.**
        TEST(RtxRunRecordTest, eachFiguresPeakNamesTheStopThatFoundIt)
        {
            RunRecord record;
            record.begin(SessionRequest{}, Counters{});
            BenchPlace seydaNeen;
            seydaNeen.mView = "seyda-neen";
            record.add(seydaNeen);

            // **The process's peak, resident and swapped together**: 1000 + 200 = 1200 MiB at balmora over vivec's
            // 900 + 100 = 1000, with the heap there 300 MiB taken and 250 in use, 50 free, of which the
            // five arenas keep 2, 30, 0, 10 and 8: the four keeping the most, 30, 10, 8 and 2.
            constexpr std::uint64_t sMiB = std::uint64_t{ 1 } << 20;
            const HostMemory balmoraHost{ .mMemory = { .mAnonymousResident = 1000 * sMiB,
                                              .mAnonymousElsewhere = 200 * sMiB,
                                              .mResident = 1100 * sMiB,
                                              .mResidentMost = 1300 * sMiB },
                .mHeap = Platform::HeapHeld{ .mTaken = 300 * sMiB,
                    .mInUse = 250 * sMiB,
                    .mArenas = { { .mTaken = 40 * sMiB, .mFree = 2 * sMiB },
                        { .mTaken = 100 * sMiB, .mFree = 30 * sMiB }, { .mTaken = 20 * sMiB, .mFree = 0 },
                        { .mTaken = 60 * sMiB, .mFree = 10 * sMiB }, { .mTaken = 80 * sMiB, .mFree = 8 * sMiB } } } };
            const HostMemory vivecHost{ .mMemory
                = { .mAnonymousResident = 900 * sMiB, .mAnonymousElsewhere = 100 * sMiB },
                .mHeap = std::nullopt };

            // **The device's peak by use**: balmora's 100 + 50 + 900 = 1050 MiB over seyda-neen's nought and vivec's
            // 100 + 50 + 850 = 1000; what is kept for the frame is no use.
            BenchPlace balmora;
            balmora.mView = "balmora";
            balmora.mHeld.mDevice.mUses = Rtx::MemoryUses{
                .mFrame = 100 * sMiB, .mFrameReserve = 400 * sMiB, .mEssential = 50 * sMiB, .mContent = 900 * sMiB
            };
            BenchPlace vivec;
            vivec.mView = "vivec";
            vivec.mHeld.mDevice.mUses = Rtx::MemoryUses{
                .mFrame = 100 * sMiB, .mFrameReserve = 4000 * sMiB, .mEssential = 50 * sMiB, .mContent = 850 * sMiB
            };
            // **The geometry's peak**, host and device together: vivec's 40 + 60 MiB over balmora's 30 + 50.
            balmora.mHeld.mContent
                = Rtx::ContentMemory{ .mVertexEnd = 1'000'000, .mGeometryBytes = 30 * sMiB, .mReader = {} };
            balmora.mHeld.mScene.mGeometryBytes = 50 * sMiB;
            vivec.mHeld.mContent = Rtx::ContentMemory{ .mVertexEnd = 1'600'000,
                .mVerticesUsed = 1'500'000,
                .mIndexEnd = 3'000'000,
                .mIndicesUsed = 2'400'000,
                .mRestingVertices = 300'000,
                .mRestingIndices = 600'000,
                .mVertexHoles = 12,
                .mIndexHoles = 34,
                .mGeometryBytes = 40 * sMiB,
                .mReader = {},
                .mRing = {} };
            vivec.mHeld.mScene.mGeometryBytes = 60 * sMiB;
            // **The ring, the reader and the game at their peaks**: vivec's
            // 10 - 4 = 6 meshes standing nowhere over balmora's 3 - 3; balmora's reader room of 10 MiB over vivec's 8;
            // vivec's 40 cell stores over 30.
            constexpr std::uint64_t sVertices = 1'000'000;
            vivec.mHeld.mContent.mRing.mByDistance[2] = Rtx::RingDistance{ .mPlacements = 20,
                .mPlacementsStanding = 9,
                .mMeshes = 10,
                .mMeshesStanding = 4,
                .mVertices = sVertices,
                .mVerticesStanding = 4 * sVertices / 10 };
            balmora.mHeld.mContent.mRing.mByDistance[0]
                = Rtx::RingDistance{ .mPlacements = 3, .mPlacementsStanding = 3, .mMeshes = 3, .mMeshesStanding = 3 };
            balmora.mHeld.mContent.mReader
                = Rtx::ReaderMemory{ .mLentBytes = 10 * sMiB, .mLentContentBytes = 5 * sMiB };
            vivec.mHeld.mContent.mReader = Rtx::ReaderMemory{ .mSpareBytes = 8 * sMiB };
            balmora.mHeld.mGame = GameHeld{ .mLoadedCells = 30 };
            vivec.mHeld.mGame = GameHeld{ .mLoadedCells = 40, .mPreloadedCells = 1 };
            balmora.mHeld.mHost = balmoraHost;
            vivec.mHeld.mHost = vivecHost;
            record.add(balmora);
            record.add(vivec);
            record.finish(SessionRequest{});
            EXPECT_NE(record.getReport().find("\n3 places"), std::string::npos) << record.getReport();
            EXPECT_NE(record.getReport().find("\nthe device held at most 1050.0 MiB by use, at balmora: frame 100.0 of "
                                              "400.0 kept   essential 50.0, growth 0.0   content 900.0\n"),
                std::string::npos)
                << record.getReport();
            EXPECT_NE(record.getReport().find("\nthe geometry reached at most 1.60 M vertices and 3.00 M indices, at "
                                              "vivec: 0.30 M and 0.60 M of them resting, 0.10 M and 0.60 M in 12 "
                                              "and 34 holes; 40.0 MiB on the host, 60.0 MiB on the device\n"),
                std::string::npos)
                << record.getReport();
            EXPECT_NE(
                record.getReport().find("\nthe ring held at most 6 meshes standing in no placement, 0.60 M "
                                        "vertices, at vivec\nthe reader held at most 10.0 MiB of room for 5.0 MiB "
                                        "of models, at balmora\nthe game held at most 40 cell stores loaded, at "
                                        "vivec\n"),
                std::string::npos)
                << record.getReport();
            EXPECT_NE(record.getReport().find(
                          "\nthe process's anonymous memory at its most, at balmora:\n  the process held 1200.0 MiB of "
                          "anonymous memory, 200.0 MiB of it swapped out, with 1100.0 MiB of every kind resident, "
                          "1300.0 at the most since it "
                          "started; the heap took 300.0 MiB, 50.0 MiB of it free, in "
                          "5 arenas, the most free 30.0 of 100.0 MiB, 10.0 of 60.0 MiB, 8.0 of 80.0 MiB, "
                          "2.0 of 40.0 MiB\n"),
                std::string::npos)
                << record.getReport();
        }

        /// **A save adds what the record gained since the last, a line each, and writes nothing twice**: the header
        /// before the first place, each place once however often the run saves, and the findings' counts where they
        /// moved. What a tour does after every leg, so a save costs a place's worth and one that dies has said how far
        /// it came; the end adds what is left, and a record that measured nothing is still its header.
        TEST(RtxRunRecordTest, aSaveAddsWhatTheRecordGainedALineEach)
        {
            const std::filesystem::path folder = TestingOpenMW::currentTestDirPath() / "record-lines";
            std::filesystem::remove_all(folder);
            std::filesystem::create_directories(folder);
            const auto linesOf = [](const std::filesystem::path& path) {
                std::vector<std::string> lines;
                std::ifstream file(path);
                for (std::string line; std::getline(file, line);)
                    lines.push_back(line.substr(0, 18));
                return lines;
            };
            const auto placeAt = [](const std::string_view view) {
                BenchPlace place;
                place.mView = view;
                return place;
            };

            SessionRequest request;
            std::get<Flies>(request.mPurpose).mFiles.mJson = folder / "tour.jsonl";
            {
                // **Nothing before the first place**: a tour whose first leg failed saves there, and a header
                // written then would state the whole record's extents and reconstruction before any stop filled
                // them.
                RunRecord record;
                record.count(FindingCounts{ .mFaults = 1, .mCosts = 0, .mExpected = 0 });
                record.save(request);
                EXPECT_FALSE(std::filesystem::exists(std::get<Flies>(request.mPurpose).mFiles.mJson))
                    << "a save ahead of the first place wrote";
                record.count(FindingCounts{ .mFaults = 0, .mCosts = 0, .mExpected = 0 });
                record.add(placeAt("leg-1"));
                record.count(FindingCounts{ .mFaults = 0, .mCosts = 2, .mExpected = 0 });
                record.save(request);
                record.save(request);
                record.add(placeAt("leg-2"));
                record.save(request);
                record.add(placeAt("leg-3"));
                record.count(FindingCounts{ .mFaults = 1, .mCosts = 2, .mExpected = 0 });
                record.finish(request);
                EXPECT_NE(record.getReport().find(
                              "wrote " + Files::pathToUnicodeString(std::get<Flies>(request.mPurpose).mFiles.mJson)),
                    std::string::npos)
                    << record.getReport();
            }
            EXPECT_EQ(linesOf(std::get<Flies>(request.mPurpose).mFiles.mJson),
                (std::vector<std::string>{ R"({"header": {"recor)", R"({"place": {"view":)", R"({"findings": {"fau)",
                    R"({"place": {"view":)", R"({"place": {"view":)", R"({"findings": {"fau)" }));

            std::get<Flies>(request.mPurpose).mFiles.mJson = folder / "nothing.jsonl";
            RunRecord nothing;
            nothing.finish(request);
            EXPECT_EQ(linesOf(std::get<Flies>(request.mPurpose).mFiles.mJson),
                (std::vector<std::string>{ R"({"header": {"recor)" }));
        }

        /// **A record that cannot be written fails the run and keeps its report.** The close runs inside
        /// the engine's frame, so a throw from there would lose every measured place; a path nobody can
        /// write is one line under them and a status of 1.
        TEST(RtxRunRecordTest, aFileItCannotWriteFailsTheRunAndKeepsTheReport)
        {
            const std::filesystem::path nowhere = TestingOpenMW::currentTestDirPath() / "no-such-folder" / "deeper";
            std::filesystem::remove_all(nowhere.parent_path());

            RunRecord record;
            BenchPlace measured;
            measured.mView = "seyda-neen";
            record.add(measured);
            const std::string place = record.getReport();

            SessionRequest request;
            std::get<Flies>(request.mPurpose).mFiles.mHashes = nowhere / "hashes.csv";
            std::get<Flies>(request.mPurpose).mFiles.mJson = nowhere / "record.json";
            record.finish(request);

            const SessionResult result = record.conclude(nullptr);
            EXPECT_EQ(result.mExitStatus, ExitStatus::Failed);
            EXPECT_EQ(result.mReport.find(place), 0u) << result.mReport;
            EXPECT_NE(result.mReport.find("could not write " + Files::pathToUnicodeString(nowhere / "hashes.csv")),
                std::string::npos)
                << result.mReport;
            EXPECT_NE(result.mReport.find("could not write " + Files::pathToUnicodeString(nowhere / "record.json")),
                std::string::npos)
                << result.mReport;
            EXPECT_EQ(result.mReport.find("wrote"), std::string::npos) << result.mReport;
        }

        /// **A run that failed before its last stop is closed for the stops it reached**, so the record of
        /// the run before it does not stand at the path as this one's. A frame noted and never pictured is
        /// dropped rather than written as a hash of nothing, and the run fails.
        TEST(RtxRunRecordTest, anAbandonedRunWritesWhatItReachedAndFails)
        {
            const std::filesystem::path hashes = TestingOpenMW::currentTestDirPath() / "abandoned-hashes.csv";
            {
                std::ofstream stale(hashes);
                stale << "the run before\n";
            }

            RunRecord record;
            record.getHashes().note("seyda-neen", 1, 10, ScenePartDigests{});
            Rtx::FrameResult finished;
            finished.mFrame = 10;
            finished.mDigest = Rtx::FrameDigest{};
            ASSERT_TRUE(record.getHashes().picture(finished).has_value());
            record.getHashes().note("seyda-neen", 2, 11, ScenePartDigests{});

            SessionRequest request;
            std::get<Flies>(request.mPurpose).mFiles.mHashes = hashes;
            record.abandon(request);

            EXPECT_EQ(record.conclude(nullptr).mExitStatus, ExitStatus::Failed);
            EXPECT_EQ(record.getHashes().frameCount(), 1u) << "the frame whose picture never came";
            EXPECT_NE(record.getReport().find("wrote 1 frame hashes"), std::string::npos) << record.getReport();

            std::ostringstream read;
            read << std::ifstream(hashes).rdbuf();
            EXPECT_EQ(read.str().find("the run before"), std::string::npos) << read.str();
            EXPECT_NE(read.str().find("seyda-neen,1,"), std::string::npos) << read.str();
        }

        /// **A run that begins removes everything the last run wrote where it writes**: its hashes, JSON,
        /// each stop's capture, frame times, sheet, map tile, doll and mean, and the measured frames'
        /// pictures, `view-frame.png`, so a run that dies early leaves nothing another build wrote beside
        /// its pictures. What the run does not name stays: another view's pictures, and a file of the
        /// stop's name that is no frame's.
        TEST(RtxRunRecordTest, aRunThatBeginsRemovesTheLastRunsOutputs)
        {
            const std::filesystem::path folder = TestingOpenMW::currentTestDirPath() / "begun";
            std::filesystem::create_directories(folder);

            Stop stop;
            stop.mPlace.mName = "pier";
            stop.mActions.mCapture = Actions::Capture{ .mFile = folder / "pier.png" };
            stop.mActions.mFrameTimes = folder / "pier.txt";
            stop.mActions.mMapTile = folder / "pier-map.png";
            stop.mActions.mDoll = Actions::Doll{ .mWho = "someone", .mFile = folder / "pier-doll.png" };
            stop.mActions.mMean = Actions::Mean{ .mFile = folder / "mean.png", .mOf = 2 };

            SessionRequest request;
            request.mStops = { stop };
            std::get<Flies>(request.mPurpose).mFiles.mHashes = folder / "hashes.csv";
            std::get<Flies>(request.mPurpose).mFiles.mJson = folder / "begun.json";
            request.mPictures = folder;

            const std::vector<std::string> earlier{ "hashes.csv", "begun.json", "pier.png", "pier.txt", "pier-map.png",
                "pier-doll.png", "mean.png", "pier-1.png", "pier-24.png" };
            const std::vector<std::string> kept{ "deck-1.png", "pier-notes.png", "pier-1.txt" };
            for (const std::vector<std::string>* names : { &earlier, &kept })
                for (const std::string& name : *names)
                    std::ofstream(folder / name) << "the run before\n";

            // The record and the hashes go as the run begins, and each stop's files where the stops are known: a
            // tour's are not until its world stands.
            RunRecord record;
            record.begin(request, Counters{});
            for (const std::string& name : { "hashes.csv", "begun.json" })
                EXPECT_FALSE(std::filesystem::exists(folder / name)) << "the last run's " << name << " stood";
            EXPECT_TRUE(std::filesystem::exists(folder / "pier.png")) << "no stop is known yet";
            record.expect(request.mStops, request);

            for (const std::string& name : earlier)
                EXPECT_FALSE(std::filesystem::exists(folder / name)) << "the last run's " << name << " stood";
            for (const std::string& name : kept)
                EXPECT_TRUE(std::filesystem::exists(folder / name)) << name << " is no output of this run";

            // **A run that only plans removes nothing and writes nothing**: the record of the tour before it stands.
            // Written as bytes: a text stream writes the newline as two on Windows, and the size below is the bytes'.
            std::ofstream(folder / "begun.json", std::ios::binary) << "the tour before\n";
            SessionRequest plan;
            plan.mPurpose = PlansOnly{};
            RunRecord planned;
            planned.begin(plan, Counters{});
            planned.save(plan);
            planned.finish(plan);
            EXPECT_EQ(std::filesystem::file_size(folder / "begun.json"), 16u) << "\"the tour before\" and its newline";
            EXPECT_EQ(planned.getReport().find("wrote"), std::string::npos) << planned.getReport();
            EXPECT_EQ(planned.conclude(nullptr).mExitStatus, ExitStatus::Passed);
        }
    }
}
