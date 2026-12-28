#include <algorithm>
#include <array>
#include <chrono>
#include <limits>
#include <optional>
#include <string>
#include <string_view>

#include <gtest/gtest.h>

#include <apps/rtxtool/instruments/cardwatch.hpp>
#include <apps/rtxtool/instruments/gpuclock.hpp>
#include <apps/rtxtool/instruments/resourcecaches.hpp>
#include <apps/rtxtool/model/counters.hpp>
#include <apps/rtxtool/model/placefigures.hpp>
#include <apps/rtxtool/model/premises.hpp>
#include <apps/rtxtool/model/recordline.hpp>
#include <components/contentstore/store.hpp>
#include <components/platform/heap.hpp>
#include <components/platform/process.hpp>
#include <components/rtx/image/texturedata.hpp>
#include <components/rtx/renderer/devicetraffic.hpp>
#include <components/rtx/renderer/scenestats.hpp>
#include <components/rtx/residency/missingresidents.hpp>
#include <components/rtx/residency/residency.hpp>
#include <components/rtx/scene/mesh.hpp>

namespace RtxTool
{
    namespace
    {
        /// A name is written into the record as a JSON string, whatever it holds: a view, a cell,
        /// a suite and a process holding the card are all somebody else's text, and a quote left
        /// bare in one ended the record there.
        TEST(RtxRecordLineTest, theRecordWritesEveryNameAsAJsonString)
        {
            BenchPlace place;
            place.mView = R"(say "hi")";
            place.mCell = R"(C:\Vivec)";
            place.mWeather = "Clear";
            place.mCard.mViewed = true;
            place.mCard.mHolders.push_back(CardHolder{ .mName = "tab\there", .mSamples = 1 });

            // **A line each, ending in its line break and holding no other**, a name's own written as its escape: what
            // lets a run add a place to its record without writing the record again.
            const std::string headerLine = recordHeaderLine(BenchHeader{ .mSuite = "a\nb" });
            const std::string placeLine = recordPlaceLine(place, Counters{});
            constexpr std::string_view headerOpens = R"({"header": {"record": 3, "shared": ["asserts", )";
            constexpr std::string_view headerCloses = R"("hugePageShare": null}})"
                                                      "\n";
            constexpr std::string_view placeOpens = R"({"place": {"view": "say \"hi\"", )";
            EXPECT_TRUE(headerLine.starts_with(headerOpens)) << headerLine;
            EXPECT_TRUE(headerLine.ends_with(headerCloses)) << headerLine;
            EXPECT_EQ(std::ranges::count(headerLine, '\n'), 1);
            EXPECT_TRUE(placeLine.starts_with(placeOpens)) << placeLine;
            EXPECT_TRUE(placeLine.ends_with("}}\n")) << placeLine;
            EXPECT_EQ(std::ranges::count(placeLine, '\n'), 1);
            const std::string json = headerLine + placeLine;

            // Named outside the assertions: MSVC's preprocessor reads a raw string's `\"` inside a
            // macro argument as the end of the literal.
            constexpr std::string_view quote = R"("view": "say \"hi\"")";
            constexpr std::string_view backslash = R"("cell": "C:\\Vivec")";
            constexpr std::string_view newline = R"("suite": "a\nb")";
            constexpr std::string_view tab = R"({"name": "tab\there")";

            EXPECT_NE(json.find(quote), std::string::npos) << json;
            EXPECT_NE(json.find(backslash), std::string::npos) << json;
            EXPECT_NE(json.find(newline), std::string::npos) << json;
            EXPECT_NE(json.find(tab), std::string::npos) << json;
        }

        /// The clock goes into the record with the mean and the count a frame time is read against,
        /// so two records say whether they ran at one clock; and what the instrument could not
        /// read is null, not nought. Core (1785 + 2070 + 1980) / 3 = 1945 over 3, memory
        /// (9001 + 8000) / 2 = 8500 over 2.
        ///
        /// **And the frame thread's counts, every one of them**, which the report's line reads as
        /// ratios: null where nothing was counted.
        TEST(RtxRecordLineTest, theRecordWritesTheClockAndTheThreadsCountsAsTheReportReadsThem)
        {
            std::array<BenchPlace, 2> places;
            BenchPlace& place = places[0];
            place.mClock = GpuClock::reading(1785, 9001, std::nullopt, std::nullopt);
            place.mClock.add(GpuClock::reading(2070, 8000, std::nullopt, std::nullopt));
            place.mClock.add(GpuClock::reading(1980, std::nullopt, std::nullopt, std::nullopt));
            place.mThread = ThreadCounts{ .mCycles = 5000,
                .mInstructions = 8000,
                .mCacheMisses = 24,
                .mRunningNs = 1000,
                .mEfficiencyNs = 250,
                .mCounted = 0.5,
                .mKernelCounted = true,
                .mTwoKinds = true,
                .mRead = true };

            const std::string json = recordPlaceLine(places[0], Counters{}) + recordPlaceLine(places[1], Counters{});

            constexpr std::string_view clock = R"("clock": {"core": {"meanMhz": 1945, "lowestMhz": 1785, )"
                                               R"("highestMhz": 2070, "readings": 3}, "memory": {"meanMhz": 8500, )"
                                               R"("lowestMhz": 8000, "highestMhz": 9001, "readings": 2}, )"
                                               R"("temperatureC": null, "throttle": null})";
            EXPECT_NE(json.find(clock), std::string::npos) << json;

            constexpr std::string_view counted = R"("thread": {"cycles": 5000, "instructions": 8000, )"
                                                 R"("cacheMisses": 24, "runningNs": 1000, "efficiencyNs": 250, )"
                                                 R"("counted": 0.5000, "kernelCounted": true, "twoKinds": true}})";
            constexpr std::string_view uncounted = R"("thread": null})";
            EXPECT_NE(json.find(counted), std::string::npos) << json;
            EXPECT_NE(json.find(uncounted), std::string::npos) << json;
        }

        /// **Every fraction in the record is a JSON number or `null`**: a figure of no samples is not finite, which
        /// JSON has no number for and Python's `json` refuses as `nan`, and the record is read by both.
        TEST(RtxRecordLineTest, aFigureThatIsNotFiniteIsWrittenAsNull)
        {
            std::array<BenchPlace, 1> places;
            places[0].mWallSeconds = std::numeric_limits<double>::quiet_NaN();
            places[0].mHitPercentLeast = std::numeric_limits<double>::infinity();
            places[0].mTravelled = 0.5;
            BenchHeader header;
            header.mHugePageShare = std::numeric_limits<float>::quiet_NaN();

            const std::string json = recordHeaderLine(header) + recordPlaceLine(places[0], Counters{});

            EXPECT_NE(json.find(R"("wallSeconds": null, "hitPercentLeast": null, )"), std::string::npos) << json;
            EXPECT_NE(json.find(R"("travelled": 0.5000, )"), std::string::npos) << json;
            EXPECT_NE(json.find(R"("hugePageShare": null})"), std::string::npos) << json;
            for (const std::string_view word : { ": nan", ": -nan", ": inf", ": -inf" })
                EXPECT_EQ(json.find(word), std::string::npos) << word << " in " << json;
        }

        /// **The record writes the place's scene, its memory and its content whole**: every count of
        /// the scene's instances and what it holds, every heap the device stated, each figure under its
        /// own name, the uses, and every count of the mirror's content and its reader. Each a different
        /// number, so a field written under another's name is told apart.
        TEST(RtxRecordLineTest, theRecordWritesThePlacesSceneMemoryAndContentWhole)
        {
            BenchPlace place;
            place.mHeld.mScene = Rtx::SceneStats{ .mInstances = Rtx::InstanceCounts{ .mPlaced = 41,
                                                      .mCutout = 42,
                                                      .mWater = 43,
                                                      .mMedium = 44,
                                                      .mAdditive = 45,
                                                      .mFirstPerson = 46,
                                                      .mMapped = 47,
                                                      .mModMapped = 65,
                                                      .mRelief = 49 },
                .mInstanceSlots = 50,
                .mStructureBytes = 51,
                .mStructureLiveBytes = 52,
                .mTableBytes = 53,
                .mGeometryBytes = 66,
                .mWorkBytes = 54,
                .mCompactableBytes = 55,
                .mCompactableNowBytes = 56,
                .mStructureMovedBytes = 67,
                .mTextureMovedBytes = 68,
                .mRebuilt = 57,
                .mTextureCount = 58,
                .mTextureBytes = 59,
                .mTextureBytesBySource = Rtx::TextureSourceBytes{ .mFiles = 60,
                    .mSpriteBakes = 61,
                    .mGroundComposites = 62,
                    .mGroundGloss = 63 },
                .mReducedTextureCount = 64 };
            place.mHeld.mDriver = Platform::Process::DriverMemory{
                .mTotalVram = 71, .mResidentVram = 72, .mTotalGtt = 73, .mResidentGtt = 74, .mResidentCpu = 75
            };
            place.mHeld.mDevice.mHeapCount = 2;
            place.mHeld.mDevice.mHeaps[0] = Rtx::HeapUse{
                .mSize = 1, .mBudget = 2, .mHeld = 3, .mReserved = 4, .mLive = 5, .mBlocks = 6, .mDeviceLocal = true
            };
            place.mHeld.mDevice.mHeaps[1] = Rtx::HeapUse{ .mSize = 7 };
            place.mHeld.mDevice.mUses = Rtx::MemoryUses{
                .mFrame = 10, .mFrameReserve = 11, .mEssential = 12, .mEssentialGrowth = 17, .mContent = 13
            };
            place.mHeld.mContent = Rtx::ContentMemory{ .mVertexEnd = 21,
                .mVerticesUsed = 22,
                .mIndexEnd = 23,
                .mIndicesUsed = 24,
                .mRestingVertices = 40,
                .mRestingIndices = 41,
                .mVertexHoles = 43,
                .mIndexHoles = 44,
                .mGeometryBytes = 42,
                .mLayerEnd = 25,
                .mMaskEnd = 26,
                .mRigRunEnd = 27,
                .mInfluenceEnd = 28,
                .mOffsetEnd = 29,
                .mPoseEnd = 30,
                .mBindVertexEnd = 31,
                .mRestingTextures = 38,
                .mReader = Rtx::ReaderMemory{ .mLentModels = 32,
                    .mSpareModels = 33,
                    .mFiledModels = 34,
                    .mLentBytes = 35,
                    .mSpareBytes = 36,
                    .mFiledBytes = 37,
                    .mLentContentBytes = 61,
                    .mFiledContentBytes = 62 },
                .mRing = {} };
            place.mHeld.mContent.mRing.mByDistance[1] = Rtx::RingDistance{ .mPlacements = 55,
                .mPlacementsStanding = 56,
                .mMeshes = 57,
                .mMeshesStanding = 58,
                .mVertices = 59,
                .mVerticesStanding = 60 };

            place.mCounted.mTexelReads.mCounts = { 47, 48, 49 };
            place.mCounted.mTexelReads.mBytes = { 51, 52, 53 };
            place.mCounted.mTexelReads.mChainsFoundWhole = 54;
            place.mCounted.mTexelReads.mCancelled = 66;
            Rtx::ResidencyReport residency;
            residency.mOpsIssued = 81;
            residency.mBytesUploaded = 82;
            residency.mBytesUploadedAgain = 67;
            residency.mBytesCopied = 83;
            residency.mBelowWant = 84;
            residency.mStarvedTextures = 87;
            residency.mStarvedStructures = 88;
            residency.mSlots.mSlotsLive = 89;
            residency.mSlots.mSlotsRetiring = 90;
            residency.mSlots.mBytesHeld = 91;
            residency.mSlots.mBytesInSlots = 60;
            residency.mCapBytes = 92;
            place.mPeak.mResidency.take(
                residency, Rtx::SceneLack{ .mShown = { .mAsked = 85, .mMeshes = 86 }, .mDeferredTextures = 8 });
            place.mPeak.mSystemRead = std::chrono::microseconds(2500);
            place.mSampleMs = 1.25;
            place.mHeld.mGame = GameHeld{ .mLoadedCells = 63, .mPreloadedCells = 64 };
            place.mHeld.mCaches = CachesHeld{ .mResources = { { .mName = "Node", .mEntries = 121, .mBytes = 122 } },
                .mNavigatorBytes = 123,
                .mNavigatorUsedTiles = 124,
                .mNavigatorKeptTiles = 125,
                .mBudgetHeld = 126,
                .mBudgetBytes = 127 };
            place.mHeld.mMachine = MachineMemory{ .mAvailable = 128, .mFileCache = 129 };
            place.mHeld.mHost = HostMemory{ .mMemory = { .mAnonymousResident = 101,
                                                .mAnonymousElsewhere = 102,
                                                .mElsewhereIs = Platform::Process::MemoryHeld::Elsewhere::SwappedOut,
                                                .mResident = 130,
                                                .mResidentMost = 131 },
                .mHeap = Platform::HeapHeld{ .mTaken = 103, .mInUse = 104, .mArenas = { {}, {} } } };
            place.mCounted.mResidency = Rtx::ResidencyTotals{ .mFrames = 141,
                .mOpsIssued = 142,
                .mBytesUploaded = 143,
                .mBytesUploadedAgain = 144,
                .mBytesCopied = 145,
                .mTrianglesBuilt = 146,
                .mTightCopies = 147,
                .mBlocksRefused = 148,
                .mDrainsAbandoned = 149,
                .mDrainWaitFrames = 150 };
            place.mCounted.mDevice
                = Rtx::DeviceTraffic{ .mBufferBytes = 151, .mImageBytes = 152, .mReadBackBytes = 153 };
            place.mCounted.mCompactionStalls = 177;
            place.mCounted.mStore = ContentStore::Stats{ .mFound = 154,
                .mReadBytes = 155,
                .mMissed = 156,
                .mHeld = 157,
                .mUnheld = 158,
                .mRefused = 159,
                .mAdopted = 176,
                .mWritten = 160,
                .mWrittenBytes = 161,
                .mDropped = 162,
                .mSuperseded = 173,
                .mStale = 174,
                .mOutdated = 175 };
            place.mCounted.mCaches = CacheAsks{ .mResources = { { .mName = "Node",
                                                    .mAsks = 163,
                                                    .mHits = 164,
                                                    .mLoaded = 165,
                                                    .mReloaded = 166,
                                                    .mCoalesced = 167,
                                                    .mExpired = 168 } },
                .mNavigatorAsks = 169,
                .mNavigatorHits = 170,
                .mNavigatorStoreReads = 171,
                .mNavigatorStoreWrites = 172,
                .mStarvedLooks = 65 };
            using namespace std::chrono_literals;
            place.mCounted.mProcess = Platform::Process::Usage{ .mLived = 1500ms,
                .mUser = 250ms,
                .mSystem = 125ms,
                .mFaults = 105,
                .mCalls = Platform::Process::Usage::Calls{ .mReadCalls = 107,
                    .mWriteCalls = 108,
                    .mReadBytes = 109,
                    .mWrittenBytes = 110 },
                .mMajorFaults = 106,
                .mStorage = Platform::Process::Usage::Storage{ .mReadBytes = 111, .mWrittenBytes = 112 },
                .mSwitches = Platform::Process::Usage::Switches{ .mVoluntary = 113, .mInvoluntary = 114 } };
            place.mCounted.mMachine = Platform::Process::MachineStalls{ .mMemorySome = 115us,
                .mMemoryFull = 116us,
                .mStorageSome = 117us,
                .mStorageFull = 118us,
                .mSwappedInBytes = 119,
                .mSwappedOutBytes = 120 };

            // What the place spent is handed in (`RunRecord::spentAt`): here its counts whole, as the first place's
            // are.
            const std::string json = recordPlaceLine(place, place.mCounted);

            constexpr std::string_view scene
                = R"("scene": {"instances": 41, "instanceSlots": 50, "cutoutInstances": 42, "waterInstances": 43, )"
                  R"("mediumInstances": 44, "additiveInstances": 45, "firstPersonInstances": 46, )"
                  R"("mappedInstances": 47, "modMappedInstances": 65, "reliefInstances": 49, )"
                  R"("structureBytes": 51, )"
                  R"("structureLiveBytes": 52, "compactableBytes": 55, "compactableNowBytes": 56, )"
                  R"("structureMovedBytes": 67, "textureMovedBytes": 68, "rebuilt": 57, )"
                  R"("tableBytes": 53, "geometryBytes": 66, "workBytes": 54, "textureCount": 58, "textureBytes": 59, )"
                  R"("reducedTextureCount": 64, "textureBytesBySource": {"files": 60, "spriteBakes": 61, )"
                  R"("groundComposites": 62, "groundGloss": 63}})";
            constexpr std::string_view memory
                = R"("device": {"heaps": [{"size": 1, "budget": 2, "held": 3, "reserved": 4, "live": 5, "blocks": 6, )"
                  R"("deviceLocal": true}, {"size": 7, "budget": 0, "held": 0, "reserved": 0, "live": 0, )"
                  R"("blocks": 0, "deviceLocal": false}], "uses": {"frame": 10, "frameReserve": 11, "essential": 12, )"
                  R"("essentialGrowth": 17, "content": 13}})";
            constexpr std::string_view content
                = R"("content": {"vertexEnd": 21, "verticesUsed": 22, "indexEnd": 23, "indicesUsed": 24, )"
                  R"("restingVertices": 40, "restingIndices": 41, "vertexHoles": 43, "indexHoles": 44, )"
                  R"("geometryBytes": 42, )"
                  R"("layerEnd": 25, "maskEnd": 26, "rigRunEnd": 27, "influenceEnd": 28, "offsetEnd": 29, )"
                  R"("poseEnd": 30, "bindVertexEnd": 31, "restingTextures": 38, )"
                  R"("reader": {"lentModels": 32, "spareModels": 33, )"
                  R"("filedModels": 34, "lentBytes": 35, "spareBytes": 36, "filedBytes": 37, )"
                  R"("lentContentBytes": 61, "filedContentBytes": 62}, "ring": [{"placements": 0, )"
                  R"("placementsStanding": 0, "meshes": 0, "meshesStanding": 0, "vertices": 0, "verticesStanding": 0}, )"
                  R"({"placements": 55, "placementsStanding": 56, "meshes": 57, "meshesStanding": 58, "vertices": 59, )"
                  R"("verticesStanding": 60}, {"placements": 0,)";
            EXPECT_NE(json.find(scene), std::string::npos) << json;
            EXPECT_NE(json.find(memory), std::string::npos) << json;
            EXPECT_NE(
                json.find(R"(, "driver": {"totalVram": 71, "residentVram": 72, "totalGtt": 73, "residentGtt": 74, )"
                          R"("residentCpu": 75}, "content": )"),
                std::string::npos)
                << json;
            EXPECT_NE(json.find(content), std::string::npos) << json;
            // **The three groups, each figure under the group it is of**: what stood, the most, and what was spent.
            EXPECT_NE(json.find(R"("weather": "", "held": {"scene": {)"), std::string::npos) << json;
            EXPECT_NE(
                json.find(
                    R"(, "game": {"loadedCells": 63, "preloadedCells": 64}, "caches": {"resources": [{"name": )"
                    R"("Node", "entries": 121, "bytes": 122}], "navigatorBytes": 123, "navigatorUsedTiles": 124, )"
                    R"("navigatorKeptTiles": 125, "budgetHeld": 126, "budgetBytes": 127}, "host": )"
                    R"({"anonymousResident": 101, "swapped": 102, "committedNotResident": null, "resident": 130, )"
                    R"("heap": {"taken": 103, "inUse": 104, "arenas": 2}}, "machine": {"available": 128, )"
                    R"("fileCache": 129}}, "peak": {"residency": {"frames": 1, "opsIssued": 81, )"
                    R"("bytesUploaded": 82, "bytesCopied": 83, "belowWant": 84, "standIns": 93, )"
                    R"("deferredTextures": 8, )"
                    R"("meshesMissing": 86, "starvedTextures": 87, "starvedStructures": 88, "slotsLive": 89, )"
                    R"("slotsRetiring": 90, "bytesHeld": 91, "capBytesLeast": 92, "bytesUnusedAtMost": 31}, )"
                    R"("systemReadMs": 2.500, "hostResidentSinceStart": 131}, "spent": {"process": )"
                    R"({"livedSeconds": 1.500, )"
                    R"("userSeconds": 0.250, "systemSeconds": 0.125, "faults": 105, "majorFaults": 106, )"
                    R"("readCalls": 107, "writeCalls": 108, "readBytes": 109, "writtenBytes": 110, )"
                    R"("storageReadBytes": 111, "storageWrittenBytes": 112, "voluntarySwitches": 113, )"
                    R"("involuntarySwitches": 114}, "machine": {"memorySomeSeconds": 0.000115, )"
                    R"("memoryFullSeconds": 0.000116, "storageSomeSeconds": 0.000117, )"
                    R"("storageFullSeconds": 0.000118, "swappedInBytes": 119, "swappedOutBytes": 120}, )"
                    R"("compactionStalls": 177, "texelReads": {"file": 47, "fileBytes": 51, )"
                    R"("partner": 48, "partnerBytes": 52, "preparation": 49, "preparationBytes": 53, )"
                    R"("chainsFoundWhole": 54, "cancelled": 66}, "residency": {"frames": 141, )"
                    R"("opsIssued": 142, "bytesUploaded": 143, "bytesUploadedAgain": 144, "bytesCopied": 145, )"
                    R"("trianglesBuilt": 146, "tightCopies": 147, "blocksRefused": 148, )"
                    R"("drainsAbandoned": 149, "drainWaitFrames": 150}, "device": {"bufferBytes": 151, )"
                    R"("imageBytes": 152, "readBackBytes": 153}, "store": {"found": 154, "readBytes": 155, )"
                    R"("missed": 156, "held": 157, "unheld": 158, "refused": 159, "adopted": 176, "written": 160, )"
                    R"("writtenBytes": 161, "dropped": 162, "superseded": 173, "stale": 174, "outdated": 175}, )"
                    R"("caches": {"resources": [{"name": "Node", )"
                    R"("asks": 163, "hits": 164, "loaded": 165, "loadedAgain": 166, "waited": 167, )"
                    R"("expired": 168}], "navigatorAsks": 169, "navigatorHits": 170, )"
                    R"("navigatorStoreReads": 171, "navigatorStoreWrites": 172, "starvedLooks": 65}}, )"
                    R"("sampleMs": 1.250, "frames": )"),
                std::string::npos)
                << json;

            // **A system that keeps what is not resident committed says so under its own key**, the other null.
            place.mHeld.mHost->mMemory.mElsewhereIs = Platform::Process::MemoryHeld::Elsewhere::CommittedNotResident;
            EXPECT_NE(recordPlaceLine(place, place.mCounted)
                          .find(R"("anonymousResident": 101, "swapped": null, "committedNotResident": 102, )"),
                std::string::npos);

            // **A system that says none of it writes nulls**, and one that tells no call, storage, major fault or
            // switch apart a null for each.
            place.mHeld.mHost.reset();
            place.mHeld.mMachine = MachineMemory{};
            place.mCounted.mProcess->mCalls.reset();
            place.mCounted.mProcess->mMajorFaults.reset();
            place.mCounted.mProcess->mStorage.reset();
            place.mCounted.mProcess->mSwitches.reset();
            place.mCounted.mMachine.reset();
            place.mCounted.mStore.reset();
            const std::string without = recordPlaceLine(place, place.mCounted);
            EXPECT_NE(without.find(R"("host": null, "machine": {"available": null, "fileCache": null}}, )"),
                std::string::npos)
                << without;
            EXPECT_NE(without.find(R"("hostResidentSinceStart": null}, "spent": {"process": {"livedSeconds": 1.500, )"
                                   R"("userSeconds": 0.250, "systemSeconds": 0.125, "faults": 105, )"
                                   R"("majorFaults": null, "readCalls": null, "writeCalls": null, "readBytes": null, )"
                                   R"("writtenBytes": null, "storageReadBytes": null, "storageWrittenBytes": null, )"
                                   R"("voluntarySwitches": null, "involuntarySwitches": null}, "machine": null, )"),
                std::string::npos)
                << without;
            EXPECT_NE(without.find(R"("store": null, "caches": )"), std::string::npos) << without;
            place.mCounted.mProcess.reset();
            EXPECT_NE(recordPlaceLine(place, place.mCounted).find(R"("spent": {"process": null, "machine": null, )"),
                std::string::npos);
        }
    }
}
