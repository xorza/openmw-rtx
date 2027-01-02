#include "recordline.hpp"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <format>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>

#include <apps/rtxtool/instruments/cardwatch.hpp>
#include <apps/rtxtool/instruments/frametimes.hpp>
#include <apps/rtxtool/instruments/gpuclock.hpp>
#include <apps/rtxtool/instruments/jsontext.hpp>
#include <apps/rtxtool/instruments/resourcecaches.hpp>
#include <apps/rtxtool/instruments/threadcounters.hpp>
#include <components/common/time/clock.hpp>
#include <components/common/vitals/deed.hpp>
#include <components/contentstore/store.hpp>
#include <components/disk/filefigures.hpp>
#include <components/disk/use.hpp>
#include <components/platform/process.hpp>
#include <components/rtx/mirror/cells/contentmemory.hpp>
#include <components/rtx/mirror/cells/read/readermemory.hpp>
#include <components/rtx/preprocess/passkit/texelreads.hpp>
#include <components/rtx/renderer/devicetraffic.hpp>
#include <components/rtx/renderer/framespend.hpp>
#include <components/rtx/renderer/framezone.hpp>
#include <components/rtx/renderer/memoryreport.hpp>
#include <components/rtx/renderer/scenestats.hpp>
#include <components/rtx/residency/residency.hpp>
#include <components/threads/use.hpp>

#include "counters.hpp"
#include "placefigures.hpp"
#include "residencymost.hpp"

namespace RtxTool {
namespace {
std::string asJson(std::string_view text) {
    return jsonString(text);
}

/// Null where no reading read it.
std::string asJson(const ClockRange& range) {
    if (range.mReadings == 0) {
        return "null";
    }

    return std::format(
        R"({{"meanMhz": {}, "lowestMhz": {}, "highestMhz": {}, "readings": {}}})", range.getMeanMhz(), range.mLowestMhz,
        range.mHighestMhz, range.mReadings
    );
}

/// Null where nothing answered, so a record from a machine with no driver library says it carries no clock
/// rather than claiming one of zero; and null for each part the instrument cannot read. The mean and the
/// count are in it because they say whether two records ran at one clock.
std::string asJson(const GpuClock& clock) {
    if (!clock.mRead) {
        return "null";
    }

    const std::string throttle
        = clock.mThrottleMask.has_value() ? asJson(describeThrottle(*clock.mThrottleMask)) : "null";
    return std::format(
        R"({{"core": {}, "memory": {}, "temperatureC": {}, "throttle": {}}})", asJson(clock.mCore),
        asJson(clock.mMemory), jsonOptional(clock.mTemperatureC), throttle
    );
}

/// Null where nothing looked, for the same reason; in the record at all because a run another process drew
/// through is not the same run as one on another commit.
std::string asJson(const CardShare& card) {
    if (!card.mViewed) {
        return "null";
    }

    std::string holders = "[";
    for (std::size_t at = 0; at < card.mHolders.size(); ++at) {
        holders += std::format(
            R"({}{{"name": {}, "samples": {}}})", at == 0 ? "" : ", ", asJson(card.mHolders[at].mName),
            card.mHolders[at].mSamples
        );
    }
    holders += ']';

    return std::format(
        R"({{"seconds": {}, "samples": {}, "others": {}, "holders": {}}})", jsonNumber(card.mSeconds, 2), card.mSamples,
        card.mOthers, holders
    );
}

/// Null where nothing was counted, for the same reason; and every count, so a record read
/// against another can tell a drift in the host rows from a layout that misses more.
std::string asJson(const ThreadCounts& counts) {
    if (!counts.mRead) {
        return "null";
    }

    return std::format(
        R"({{"cycles": {}, "instructions": {}, "cacheMisses": {}, "runningNs": {}, "efficiencyNs": {}, "counted": {}, "kernelCounted": {}, "twoKinds": {}}})",
        counts.mCycles, counts.mInstructions, counts.mCacheMisses, counts.mRunningNs, counts.mEfficiencyNs,
        jsonNumber(counts.mCounted, 4), counts.mKernelCounted, counts.mTwoKinds
    );
}

/// Everything a scene came to, so the record can compare what a change cost in memory as well as in time.
/// Every field, because the report beside it chooses and a record does not: it exists to be diffed against
/// the same run on another commit, and a figure it never wrote is one nobody can go back for.
std::string asJson(const Rtx::SceneStats& scene) {
    return std::format(
        R"({{"instances": {}, "instanceSlots": {}, "cutoutInstances": {}, )"
        R"("waterInstances": {}, "mediumInstances": {}, "additiveInstances": {}, )"
        R"("firstPersonInstances": {}, "mappedInstances": {}, "modMappedInstances": {}, )"
        R"("reliefInstances": {}, )"
        R"("structureBytes": {}, "structureLiveBytes": {}, )"
        R"("compactableBytes": {}, "compactableNowBytes": {}, "structureMovedBytes": {}, )"
        R"("textureMovedBytes": {}, "rebuilt": {}, )"
        R"("tableBytes": {}, "geometryBytes": {}, "workBytes": {}, "textureCount": {}, )"
        R"("textureBytes": {}, )"
        R"("reducedTextureCount": {}, "textureBytesBySource": {{"files": {}, )"
        R"("spriteBakes": {}, "groundComposites": {}, "groundGloss": {}}}}})",
        scene.mInstances.mPlaced, scene.mInstanceSlots, scene.mInstances.mCutout, scene.mInstances.mWater,
        scene.mInstances.mMedium, scene.mInstances.mAdditive, scene.mInstances.mFirstPerson, scene.mInstances.mMapped,
        scene.mInstances.mModMapped, scene.mInstances.mRelief, scene.mStructureBytes, scene.mStructureLiveBytes,
        scene.mCompactableBytes, scene.mCompactableNowBytes, scene.mStructureMovedBytes, scene.mTextureMovedBytes,
        scene.mRebuilt, scene.mTableBytes, scene.mGeometryBytes, scene.mWorkBytes, scene.mTextureCount,
        scene.mTextureBytes, scene.mReducedTextureCount, scene.mTextureBytesBySource.mFiles,
        scene.mTextureBytesBySource.mSpriteBakes, scene.mTextureBytesBySource.mGroundComposites,
        scene.mTextureBytesBySource.mGroundGloss
    );
}

/// Every heap the device stated and every use, as the report's memory lines read them.
std::string asJson(const Rtx::MemoryReport& memory) {
    std::string heaps = "[";
    for (std::uint32_t at = 0; at < memory.mHeapCount; ++at) {
        const Rtx::HeapUse& heap = memory.mHeaps[at];
        heaps += std::format(
            R"({}{{"size": {}, "budget": {}, "held": {}, "reserved": {}, "live": {}, )"
            R"("blocks": {}, "deviceLocal": {}}})",
            at == 0 ? "" : ", ", heap.mSize, heap.mBudget, heap.mHeld, heap.mReserved, heap.mLive, heap.mBlocks,
            heap.mDeviceLocal
        );
    }
    heaps += ']';

    const Rtx::MemoryUses& uses = memory.mUses;
    return std::format(
        R"({{"heaps": {}, )"
        R"("uses": {{"frame": {}, "frameReserve": {}, "essential": {}, "essentialGrowth": {}, )"
        R"("content": {}}}}})",
        heaps, uses.mFrame, uses.mFrameReserve, uses.mEssential, uses.mEssentialGrowth, uses.mContent
    );
}

/// What the graphics driver held, by region, or null where the system states none.
std::string asJson(const std::optional<Platform::Process::DriverMemory>& driver) {
    if (!driver.has_value()) {
        return "null";
    }
    return std::format(
        R"({{"totalVram": {}, "residentVram": {}, "totalGtt": {}, "residentGtt": {}, )"
        R"("residentCpu": {}}})",
        driver->mTotalVram, driver->mResidentVram, driver->mTotalGtt, driver->mResidentGtt, driver->mResidentCpu
    );
}

/// What the mirror's content holds, every count the report's host line reads.
std::string asJson(const Rtx::ContentMemory& content) {
    const Rtx::ReaderMemory& reader = content.mReader;
    std::string out = std::format(
        R"({{"vertexEnd": {}, "verticesUsed": {}, "indexEnd": {}, "indicesUsed": {}, )"
        R"("restingVertices": {}, "restingIndices": {}, "vertexHoles": {}, "indexHoles": {}, )"
        R"("geometryBytes": {}, )"
        R"("layerEnd": {}, "maskEnd": {}, "rigRunEnd": {}, "influenceEnd": {}, )"
        R"("offsetEnd": {}, "poseEnd": {}, "bindVertexEnd": {}, )"
        R"("restingTextures": {}, )"
        R"("reader": {{"lentModels": {}, "spareModels": {}, "filedModels": {}, )"
        R"("lentBytes": {}, "spareBytes": {}, "filedBytes": {}, "lentContentBytes": {}, )"
        R"("filedContentBytes": {}}}, "ring": [)",
        content.mVertexEnd, content.mVerticesUsed, content.mIndexEnd, content.mIndicesUsed, content.mRestingVertices,
        content.mRestingIndices, content.mVertexHoles, content.mIndexHoles, content.mGeometryBytes, content.mLayerEnd,
        content.mMaskEnd, content.mRigRunEnd, content.mInfluenceEnd, content.mOffsetEnd, content.mPoseEnd,
        content.mBindVertexEnd, content.mRestingTextures, reader.mLentModels, reader.mSpareModels, reader.mFiledModels,
        reader.mLentBytes, reader.mSpareBytes, reader.mFiledBytes, reader.mLentContentBytes, reader.mFiledContentBytes
    );
    for (std::size_t distance = 0; distance < Rtx::sRingDistances; ++distance) {
        const Rtx::RingDistance& at = content.mRing.mByDistance[distance];
        out += std::format(
            R"({}{{"placements": {}, "placementsStanding": {}, "meshes": {}, )"
            R"("meshesStanding": {}, "vertices": {}, "verticesStanding": {}}})",
            distance == 0 ? "" : ", ", at.mPlacements, at.mPlacementsStanding, at.mMeshes, at.mMeshesStanding,
            at.mVertices, at.mVerticesStanding
        );
    }
    return out + "]}";
}

std::string asJson(const Rtx::TexelReads& reads) {
    return std::format(
        R"({{"file": {}, "fileBytes": {}, "partner": {}, )"
        R"("partnerBytes": {}, "preparation": {}, "preparationBytes": {}, "chainsFoundWhole": {}, )"
        R"("cancelled": {}}})",
        reads.count(Rtx::TexelRead::File), reads.bytes(Rtx::TexelRead::File), reads.count(Rtx::TexelRead::Partner),
        reads.bytes(Rtx::TexelRead::Partner), reads.count(Rtx::TexelRead::Preparation),
        reads.bytes(Rtx::TexelRead::Preparation), reads.mChainsFoundWhole, reads.mCancelled
    );
}

std::string asJson(const ResidencyMost& most) {
    return std::format(
        R"({{"frames": {}, "opsIssued": {}, "bytesUploaded": {}, "bytesCopied": {}, "belowWant": {}, )"
        R"("standIns": {}, "deferredTextures": {}, "meshesMissing": {}, "starvedTextures": {}, )"
        R"("starvedStructures": {}, "slotsLive": {}, "slotsRetiring": {}, "bytesHeld": {}, )"
        R"("capBytesLeast": {}, "bytesUnusedAtMost": {}}})",
        most.mFrames, most.mOpsIssued, most.mBytesUploaded, most.mBytesCopied, most.mBelowWant, most.mStandIns,
        most.mDeferredTextures, most.mMeshesMissing, most.mStarvedTextures, most.mStarvedStructures, most.mSlotsLive,
        most.mSlotsRetiring, most.mBytesHeld, most.mCapBytesLeast, most.mBytesUnusedAtMost
    );
}

/// What the process held, or null where the system said nothing: what is kept elsewhere under the key of
/// what it is on this system, the other null, so that no key means two things.
std::string asJson(const std::optional<HostMemory>& host) {
    if (!host.has_value()) {
        return "null";
    }
    using Platform::Process::MemoryHeld;
    const MemoryHeld& memory = host->mMemory;
    const auto elsewhere = [&](const MemoryHeld::Elsewhere is) {
        return memory.mElsewhereIs == is ? std::format("{}", memory.mAnonymousElsewhere) : std::string("null");
    };
    const std::string heap = host->mHeap.has_value()
        ? std::format(
              R"({{"taken": {}, "inUse": {}, "arenas": {}}})", host->mHeap->mTaken, host->mHeap->mInUse,
              host->mHeap->mArenas.size()
          )
        : "null";
    return std::format(
        R"({{"anonymousResident": {}, "swapped": {}, "committedNotResident": {}, )"
        R"("resident": {}, "heap": {}}})",
        memory.mAnonymousResident, elsewhere(MemoryHeld::Elsewhere::SwappedOut),
        elsewhere(MemoryHeld::Elsewhere::CommittedNotResident), memory.mResident, heap
    );
}

std::string asJson(const MachineMemory& machine) {
    return std::format(
        R"({{"available": {}, "fileCache": {}}})", jsonOptional(machine.mAvailable), jsonOptional(machine.mFileCache)
    );
}

std::string asJson(const CachesHeld& caches) {
    std::string out = R"({"resources": [)";
    for (const CachesHeld::Cache& cache : caches.mResources) {
        out += std::format(
            R"({}{{"name": {}, "entries": {}, "bytes": {}}})", &cache == caches.mResources.data() ? "" : ", ",
            asJson(cache.mName), cache.mEntries, cache.mBytes
        );
    }
    return out
        + std::format(
            R"(], "navigatorBytes": {}, "navigatorPacks": {}, )"
            R"("budgetHeld": {}, "budgetBytes": {}}})",
            caches.mNavigatorBytes, caches.mNavigatorPacks, caches.mBudgetHeld, caches.mBudgetBytes
        );
}

std::string asJson(const CacheAsks& asked) {
    std::string out = R"({"resources": [)";
    for (const CacheAsks::Cache& cache : asked.mResources) {
        out += std::format(
            R"({}{{"name": {}, "asks": {}, "hits": {}, "loaded": {}, "loadedAgain": {}, )"
            R"("waited": {}, "expired": {}}})",
            &cache == asked.mResources.data() ? "" : ", ", asJson(cache.mName), cache.mAsks, cache.mHits, cache.mLoaded,
            cache.mReloaded, cache.mCoalesced, cache.mExpired
        );
    }
    return out
        + std::format(
            R"(], "navigatorAsks": {}, "navigatorFound": {}, "navigatorBuilt": {}, )"
            R"("navigatorPacksLoaded": {}, "navigatorPacksLoadedAgain": {}, "starvedLooks": {}}})",
            asked.mNavigatorAsks, asked.mNavigatorFound, asked.mNavigatorBuilt, asked.mNavigatorPacksLoaded,
            asked.mNavigatorPacksReloaded, asked.mStarvedLooks
        );
}

std::string asJson(const Rtx::ResidencyTotals& totals) {
    return std::format(
        R"({{"frames": {}, "opsIssued": {}, "bytesUploaded": {}, "bytesUploadedAgain": {}, )"
        R"("bytesCopied": {}, "trianglesBuilt": {}, "tightCopies": {}, "blocksRefused": {}, )"
        R"("drainsAbandoned": {}, "drainWaitFrames": {}}})",
        totals.mFrames, totals.mOpsIssued, totals.mBytesUploaded, totals.mBytesUploadedAgain, totals.mBytesCopied,
        totals.mTrianglesBuilt, totals.mTightCopies, totals.mBlocksRefused, totals.mDrainsAbandoned,
        totals.mDrainWaitFrames
    );
}

std::string asJson(const Rtx::DeviceTraffic& traffic) {
    return std::format(
        R"({{"bufferBytes": {}, "imageBytes": {}, "readBackBytes": {}}})", traffic.mBufferBytes, traffic.mImageBytes,
        traffic.mReadBackBytes
    );
}

std::string asJson(const std::optional<ContentStore::Stats>& store) {
    if (!store.has_value()) {
        return "null";
    }
    return std::format(
        R"({{"found": {}, "readBytes": {}, "missed": {}, "held": {}, "unheld": {}, )"
        R"("refused": {}, "adopted": {}, "written": {}, "writtenBytes": {}, "dropped": {}, )"
        R"("superseded": {}, "stale": {}, "outdated": {}}})",
        store->mFound, store->mReadBytes, store->mMissed, store->mHeld, store->mUnheld, store->mRefused,
        store->mAdopted, store->mWritten, store->mWrittenBytes, store->mDropped, store->mSuperseded, store->mStale,
        store->mOutdated
    );
}

double secondsOf(const std::chrono::nanoseconds span) {
    return std::chrono::duration<double>(span).count();
}

/// Null where the system said nothing, and for each count it does not tell apart.
std::string asJson(const std::optional<Platform::Process::Usage>& usage) {
    if (!usage.has_value()) {
        return "null";
    }
    const auto part = [](const auto& value, const auto field) {
        return value.has_value() ? std::format("{}", (*value).*field) : std::string("null");
    };
    using Usage = Platform::Process::Usage;
    return std::format(
        R"({{"livedSeconds": {}, "userSeconds": {}, "systemSeconds": {}, "faults": {}, "majorFaults": {}, )"
        R"("readCalls": {}, "writeCalls": {}, "readBytes": {}, "writtenBytes": {}, "storageReadBytes": {}, )"
        R"("storageWrittenBytes": {}, "voluntarySwitches": {}, "involuntarySwitches": {}}})",
        jsonNumber(secondsOf(usage->mLived), 3), jsonNumber(secondsOf(usage->mUser), 3),
        jsonNumber(secondsOf(usage->mSystem), 3), usage->mFaults, jsonOptional(usage->mMajorFaults),
        part(usage->mCalls, &Usage::Calls::mReadCalls), part(usage->mCalls, &Usage::Calls::mWriteCalls),
        part(usage->mCalls, &Usage::Calls::mReadBytes), part(usage->mCalls, &Usage::Calls::mWrittenBytes),
        part(usage->mStorage, &Usage::Storage::mReadBytes), part(usage->mStorage, &Usage::Storage::mWrittenBytes),
        part(usage->mSwitches, &Usage::Switches::mVoluntary), part(usage->mSwitches, &Usage::Switches::mInvoluntary)
    );
}

std::string asJson(const std::optional<Platform::Process::MachineStalls>& stalls) {
    if (!stalls.has_value()) {
        return "null";
    }
    return std::format(
        R"({{"memorySomeSeconds": {}, "memoryFullSeconds": {}, "storageSomeSeconds": {}, )"
        R"("storageFullSeconds": {}, "cpuSomeSeconds": {}, "swappedInBytes": {}, "swappedOutBytes": {}}})",
        jsonNumber(secondsOf(stalls->mMemorySome), 6), jsonNumber(secondsOf(stalls->mMemoryFull), 6),
        jsonNumber(secondsOf(stalls->mStorageSome), 6), jsonNumber(secondsOf(stalls->mStorageFull), 6),
        jsonNumber(secondsOf(stalls->mCpuSome), 6), stalls->mSwappedInBytes, stalls->mSwappedOutBytes
    );
}

/// What stood at a place's end, every reading of it.
std::string asJson(const PlaceHeld& held) {
    return std::format(
        R"({{"scene": {}, "device": {}, "driver": {}, "content": {}, )"
        R"("game": {{"loadedCells": {}, "preloadedCells": {}}}, "caches": {}, "host": {}, )"
        R"("machine": {}}})",
        asJson(held.mScene), asJson(held.mDevice), asJson(held.mDriver), asJson(held.mContent), held.mGame.mLoadedCells,
        held.mGame.mPreloadedCells, asJson(held.mCaches), asJson(held.mHost), asJson(held.mMachine)
    );
}

/// The most a place came to: its frames' residency, the slowest read of the system's memory, and the most the
/// process had resident since it started, which the system keeps and never lowers, so a place it rose at is
/// the place that set it.
std::string asJson(const PlacePeak& peak, const std::optional<HostMemory>& host) {
    return std::format(
        R"({{"residency": {}, "systemReadMs": {}, "hostResidentSinceStart": {}}})", asJson(peak.mResidency),
        jsonNumber(Common::millisecondsOf(peak.mSystemRead), 3),
        host.has_value() ? std::format("{}", host->mMemory.mResidentMost) : std::string("null")
    );
}

/// The kinds of thread by name, and what they did by what it was and its name: two members of the place.
std::string asJson(const Threads::ThreadsUse& use) {
    std::string text = R"("threads": {)";
    for (const Threads::KindUse& kind : use.mKinds) {
        text += std::format(
            R"({}{}: {{"ours": {}, "alive": {}, "started": {}, "ranMs": {}, "readyMs": {}}})",
            &kind == use.mKinds.data() ? "" : ", ", jsonString(kind.mName), kind.mIsOurs, kind.mAlive, kind.mStarted,
            jsonNumber(Common::millisecondsOf(kind.mRan), 3),
            kind.mReady.has_value() ? jsonNumber(Common::millisecondsOf(*kind.mReady), 3) : std::string("null")
        );
    }
    text += R"(}, "deeds": [)";
    for (const Threads::DeedUse& deed : use.mDeeds) {
        text += std::format(
            R"({}{{"what": "{}", "name": {}, "count": {}, "bytes": {}, "sumMs": {}, "medianMs": {}, "p99Ms": {}, )"
            R"("worstMs": {}}})",
            &deed == use.mDeeds.data() ? "" : ", ", Common::nameOf(deed.mDoing), jsonString(deed.mLabel.getText()),
            deed.mCount, deed.mBytes, jsonNumber(Common::millisecondsOf(deed.mSum), 4),
            jsonNumber(Common::millisecondsOf(deed.mMedian), 4), jsonNumber(Common::millisecondsOf(deed.mP99), 4),
            jsonNumber(Common::millisecondsOf(deed.mLongest), 4)
        );
    }
    return text + "]";
}

std::string asJson(const Disk::FileFigures& file) {
    return std::format(
        R"("size": {}, "opens": {}, "reads": {}, "readBytes": {}, "driveBytes": {}, "writtenBytes": {}, "failures": {})",
        file.mSize, file.mOpens, file.mReads, file.mReadBytes, file.mDriveBytes, file.mWrittenBytes, file.mFailures
    );
}

std::string asJson(const std::vector<Disk::FileUse>& files) {
    std::string text = "[";
    for (const Disk::FileUse& file : files) {
        text += std::format(
            R"({}{{"name": {}, {}}})", &file == files.data() ? "" : ", ", jsonString(file.mName), asJson(file.mFigures)
        );
    }
    return text + "]";
}

/// All the files together, and those read, opened again and refused the most.
std::string asJson(const Disk::DiskUse& use) {
    return std::format(
        R"("disk": {{"files": {}, {}, "notThere": {}, "refused": {}, "openNow": {}, "openMost": {}, )"
        R"("mostRead": {}, "openedAgain": {}, "mostRefused": {}}})",
        use.mFiles, asJson(use.mAll), use.mNotThere, use.mFailures, use.mOpenNow, use.mOpenMost, asJson(use.mMostRead),
        asJson(use.mOpenedAgain), asJson(use.mRefused)
    );
}

/// What a place spent, each count's growth since the place before.
std::string asJson(const Counters& spent) {
    return std::format(
        R"({{"process": {}, "machine": {}, "compactionStalls": {}, "texelReads": {}, )"
        R"("residency": {}, "device": {}, "store": {}, "caches": {}}})",
        asJson(spent.mProcess), asJson(spent.mMachine), jsonOptional(spent.mCompactionStalls),
        asJson(spent.mTexelReads), asJson(spent.mResidency), asJson(spent.mDevice), asJson(spent.mStore),
        asJson(spent.mCaches)
    );
}

std::string asJson(const Arrivals& arrivals) {
    std::string worst = "[";
    for (const WorstFrame& frame : arrivals.mWorst.get()) {
        worst += std::format(
            R"({}{{"frameMs": {}, "arrivedMeshes": {}}})", worst.size() == 1 ? "" : ", ",
            jsonNumber(frame.getFrameMs(), 2), frame.mArrivedMeshes
        );
    }
    worst += ']';

    return std::format(
        R"({{"frames": {}, "meshes": {}, "worstMs": {}, "meanMs": {}, "worst": {}}})", arrivals.mFrames,
        arrivals.mMeshes, jsonNumber(arrivals.mWorstMs, 2), jsonNumber(arrivals.getMeanMs(), 2), worst
    );
}

std::string asJson(const Crossings& crossings) {
    return std::format(
        R"({{"count": {}, "rebuilds": {}, "worstMs": {}, "totalMs": {}}})", crossings.mCount, crossings.mRebuilds,
        jsonNumber(crossings.mWorstMs, 2), jsonNumber(crossings.mTotalMs, 2)
    );
}

std::string asJson(const FrameTimes& times) {
    return std::format(
        R"({{"median": {}, "mean": {}, "p95": {}, "p99": {}, "best": {}, "worst": {}}})", jsonNumber(times.mMedian, 4),
        jsonNumber(times.mMean, 4), jsonNumber(times.mP95, 4), jsonNumber(times.mP99, 4), jsonNumber(times.mBest, 4),
        jsonNumber(times.mWorst, 4)
    );
}

/// The counts as well as the times, because a zone's distribution is over the frames that ran it: without
/// them a record cannot tell a tenth of a millisecond every frame from seven every sixtieth.
std::string asJson(const GpuZone& zone) {
    return std::format(
        R"({{"shareMs": {}, "frames": {}, "ofFrames": {}, "times": {}}})", jsonNumber(zone.mShareMs, 4), zone.mFrames,
        zone.mOfFrames, asJson(zone.mTimes)
    );
}
} // namespace

std::string recordPlaceLine(const BenchPlace& place, const Counters& spent) {
    std::ostringstream file;
    file << std::format(
        R"({{"place": {{"view": {}, "cell": {}, "hour": {}, "weather": {}, )", asJson(place.mView), asJson(place.mCell),
        jsonNumber(place.mHour, 4), asJson(place.mWeather)
    ) << R"("held": )"
         << asJson(place.mHeld) << R"(, "peak": )" << asJson(place.mPeak, place.mHeld.mHost) << R"(, "spent": )"
         << asJson(spent) << std::format(R"(, "sampleMs": {})", jsonNumber(place.mSampleMs, 3))
         << std::format(
                R"(, "frames": {}, "wallSeconds": {}, "hitPercentLeast": {}, )", place.mFrames,
                jsonNumber(place.mWallSeconds, 4),
                place.mHitPercentLeast.has_value() ? jsonNumber(*place.mHitPercentLeast, 2) : std::string("null")
            )
         << R"("crossings": )" << asJson(place.mCrossings) << R"(, "arrivals": )" << asJson(place.mArrivals)
         << std::format(
                R"(, "overlap": {{"mean": {}, "least": {}}}, "travelled": {}, )",
                jsonNumber(place.mOverlap.getMean(), 4), place.mOverlap.mLeast, jsonNumber(place.mTravelled, 4)
            );

    for (const Rtx::Timing timing : Rtx::sTimings.values()) {
        file << std::format(R"("{}Ms": )", Rtx::sTimings.name(timing)) << asJson(place.mRows[indexOf(timing)]) << ", ";
    }

    file << R"("gpuMs": {)";

    for (std::size_t zone = 0; zone < place.mGpu.size(); ++zone) {
        file << std::format(
            R"({}{}: {})", zone == 0 ? "" : ", ", asJson(Rtx::sFrameZoneNames.name(place.mGpu[zone].mZone)),
            asJson(place.mGpu[zone])
        );
    }

    // Beside the times and not inside them, so a record read for its times reads as it did.
    file << R"(}, "gpuCounters": {)";
    for (std::size_t zone = 0; zone < place.mGpu.size() && !place.mCounterNames.empty(); ++zone) {
        file << std::format(
            R"({}{}: {{)", zone == 0 ? "" : ", ", asJson(Rtx::sFrameZoneNames.name(place.mGpu[zone].mZone))
        );
        for (std::size_t counter = 0; counter < place.mCounterNames.size(); ++counter) {
            // A counter no run read a number for is null, which JSON has and NaN it has not.
            file << std::format(
                R"({}{}: {})", counter == 0 ? "" : ", ", asJson(place.mCounterNames[counter]),
                jsonSignificant(place.mGpu[zone].mCounters[counter], 6)
            );
        }
        file << '}';
    }

    file << "}, \"clock\": " << asJson(place.mClock) << ", \"card\": " << asJson(place.mCard)
         << ", \"thread\": " << asJson(place.mThread) << ", " << asJson(place.mThreads) << ", " << asJson(place.mDisk)
         << "}}\n";
    return std::move(file).str();
}
} // namespace RtxTool
