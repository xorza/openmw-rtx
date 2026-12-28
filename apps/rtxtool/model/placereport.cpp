#include "placereport.hpp"

#include <array>
#include <bit>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <format>
#include <optional>
#include <span>
#include <string>
#include <string_view>

#include <apps/rtxtool/instruments/cardwatch.hpp>
#include <apps/rtxtool/instruments/frametimes.hpp>
#include <apps/rtxtool/instruments/gpuclock.hpp>
#include <apps/rtxtool/instruments/resourcecaches.hpp>
#include <apps/rtxtool/instruments/threadcounters.hpp>
#include <components/contentstore/store.hpp>
#include <components/platform/process.hpp>
#include <components/rtx/common/mebibytes.hpp>
#include <components/rtx/mirror/cells/contentmemory.hpp>
#include <components/rtx/mirror/cells/read/readermemory.hpp>
#include <components/rtx/preprocess/passkit/texelreads.hpp>
#include <components/rtx/renderer/devicetraffic.hpp>
#include <components/rtx/renderer/framereport.hpp>
#include <components/rtx/renderer/framespend.hpp>
#include <components/rtx/renderer/memoryreport.hpp>
#include <components/rtx/residency/residency.hpp>

#include "counters.hpp"
#include "heapdescription.hpp"
#include "hourdescription.hpp"
#include "placefigures.hpp"
#include "residencymost.hpp"

namespace RtxTool
{
    namespace
    {
        double secondsOf(const std::chrono::nanoseconds span)
        {
            return std::chrono::duration<double>(span).count();
        }

        /// One of the worst frames, as the place's report prints it: the whole frame, what it
        /// brought, and the three largest spends in it — enough to say whose the frame was.
        std::string describeWorst(const WorstFrame& frame)
        {
            return std::format("{:.1f} ms ({} meshes: {})", frame.getFrameMs(), frame.mArrivedMeshes,
                Rtx::describeStretches(frame.mSpend));
        }
    }

    std::string describeNotFinite(const Rtx::NotFinite& wrote)
    {
        std::string text = std::format("{} stores not finite", wrote.total());
        std::string_view separator = ": ";
        for (const Rtx::NotFiniteStores& kernel : wrote.kernels())
        {
            text += std::format("{}{} in {}", separator, kernel.mStores, kernel.mKernel);
            if (kernel.mFirst.has_value())
                text += std::format(" (first at {}, {})", kernel.mFirst->mX, kernel.mFirst->mY);
            separator = ", ";
        }
        return text;
    }

    std::string describeNotFiniteFrame(const Rtx::NotFiniteFrame& kept)
    {
        std::string text = std::format("frame {}, {} by {}", kept.mFrame, kept.mWidth, kept.mHeight);
        text += kept.mCentre.has_value() ? std::format(", kept around {}, {}\n", kept.mCentre->mX, kept.mCentre->mY)
                                         : std::string(": no image held a value not finite, so no window was kept\n");

        for (const Rtx::NotFiniteImage& image : kept.mImages)
        {
            text += image.mName;
            if (image.mWords)
                text += ": words, not searched\n";
            else if (image.mFirst.has_value())
                text += std::format(": first not finite at {}, {}\n", image.mFirst->mX, image.mFirst->mY);
            else
                text += ": none not finite\n";

            if (!kept.mCentre.has_value())
                continue;

            constexpr auto sRadius = static_cast<std::int64_t>(Rtx::NotFiniteImage::sRadius);
            const std::int64_t left = std::int64_t{ kept.mCentre->mX } - sRadius;
            const std::int64_t top = std::int64_t{ kept.mCentre->mY } - sRadius;
            text += std::format("  from x {}:\n", left);
            for (std::uint32_t row = 0; row < Rtx::NotFiniteImage::sSide; ++row)
            {
                const std::int64_t y = top + row;
                text += std::format("  y {}:", y);
                std::string_view separator = " ";
                for (std::uint32_t column = 0; column < Rtx::NotFiniteImage::sSide; ++column)
                {
                    const std::int64_t x = left + column;
                    text += separator;
                    separator = " | ";
                    if (x < 0 || y < 0 || std::cmp_greater_equal(x, kept.mWidth)
                        || std::cmp_greater_equal(y, kept.mHeight))
                    {
                        text += '-';
                        continue;
                    }

                    const std::array<std::uint32_t, 4>& texel
                        = image.mTexels[row * Rtx::NotFiniteImage::sSide + column];
                    if (image.mWords)
                        text += std::format(
                            "{:#010x} {:#010x} {:#010x} {:#010x}", texel[0], texel[1], texel[2], texel[3]);
                    else
                        text += std::format("{} {} {} {}", std::bit_cast<float>(texel[0]),
                            std::bit_cast<float>(texel[1]), std::bit_cast<float>(texel[2]),
                            std::bit_cast<float>(texel[3]));
                }
                text += '\n';
            }
        }
        return text;
    }

    std::string describeHostHeld(const Rtx::ContentMemory& content)
    {
        // The host's side of the device's question: runs a freed mesh left as holes, which nothing moves to close,
        // and what the cell reader keeps of models it no longer lends.
        const Rtx::ReaderMemory& reader = content.mReader;
        if (content.mVertexEnd == 0 && reader.mLentModels + reader.mSpareModels + reader.mFiledModels == 0)
            return {};

        return std::format(
            "  host  vertices {:.2f} M placed, {:.2f} M resting, {:.2f} M in holes of {:.2f} M reached   indices "
            "{:.2f} M, {:.2f} M, {:.2f} M of {:.2f} M   geometry {:.1f} MiB   reader {:.1f} MiB lent in {} models "
            "holding {:.1f}, {:.1f} MiB spare in {}, {:.1f} MiB filed unlent in {} holding {:.1f}\n"
            "  runs  layers {}   masks {}   rig runs {}   influences {}   offsets {}   pose words {}   "
            "bind vertices {}   resting textures {}\n",
            (content.mVerticesUsed - content.mRestingVertices) / 1e6, content.mRestingVertices / 1e6,
            (content.mVertexEnd - content.mVerticesUsed) / 1e6, content.mVertexEnd / 1e6,
            (content.mIndicesUsed - content.mRestingIndices) / 1e6, content.mRestingIndices / 1e6,
            (content.mIndexEnd - content.mIndicesUsed) / 1e6, content.mIndexEnd / 1e6,
            Rtx::mebibytes(content.mGeometryBytes), Rtx::mebibytes(reader.mLentBytes), reader.mLentModels,
            Rtx::mebibytes(reader.mLentContentBytes), Rtx::mebibytes(reader.mSpareBytes), reader.mSpareModels,
            Rtx::mebibytes(reader.mFiledBytes), reader.mFiledModels, Rtx::mebibytes(reader.mFiledContentBytes),
            content.mLayerEnd, content.mMaskEnd, content.mRigRunEnd, content.mInfluenceEnd, content.mOffsetEnd,
            content.mPoseEnd, content.mBindVertexEnd, content.mRestingTextures);
    }

    std::string describeGameHeld(const GameHeld& game)
    {
        if (game.mLoadedCells + game.mPreloadedCells == 0)
            return {};
        return std::format("  game  cell stores {} loaded, {} preloaded\n", game.mLoadedCells, game.mPreloadedCells);
    }

    std::string describeRingStanding(const Rtx::RingStanding& ring)
    {
        // Each distance the ring holds anything at, what stands of it beside what it holds.
        std::string out;
        for (std::size_t distance = 0; distance < Rtx::sRingDistances; ++distance)
        {
            const Rtx::RingDistance& at = ring.mByDistance[distance];
            if (at.mPlacements == 0)
                continue;
            out += std::format("   {}{}: placements {} of {}, meshes {} of {}, {:.2f} of {:.2f} M vertices", distance,
                distance + 1 == Rtx::sRingDistances ? " and past" : "", at.mPlacementsStanding, at.mPlacements,
                at.mMeshesStanding, at.mMeshes, static_cast<double>(at.mVerticesStanding) / 1e6,
                static_cast<double>(at.mVertices) / 1e6);
        }
        return out.empty() ? std::string() : "  ring  standing of held by distance" + out + "\n";
    }

    std::string describeResidency(const ResidencyMost& most)
    {
        if (most.mFrames == 0)
            return {};
        return std::format(
            "  residency at most   ops {}   uploaded {:.1f} MiB   copied {:.1f} MiB   below want {}   "
            "stand-ins {}, {} of them deferred   meshes missing {}   starved {} textures {} meshes   slots {} live {} "
            "retiring   held {:.1f} MiB, {:.1f} of it in no slot, under a cap of {:.1f} MiB at the least\n",
            most.mOpsIssued, Rtx::mebibytes(most.mBytesUploaded), Rtx::mebibytes(most.mBytesCopied), most.mBelowWant,
            most.mStandIns, most.mDeferredTextures, most.mMeshesMissing, most.mStarvedTextures, most.mStarvedStructures,
            most.mSlotsLive, most.mSlotsRetiring, Rtx::mebibytes(most.mBytesHeld),
            Rtx::mebibytes(most.mBytesUnusedAtMost), Rtx::mebibytes(most.mCapBytesLeast));
    }

    std::string describeHostMemory(const HostMemory& host)
    {
        using Platform::Process::MemoryHeld;
        const MemoryHeld& memory = host.mMemory;
        return std::format(
            "  the process held {:.1f} MiB of anonymous memory, {:.1f} MiB of it {}, with {:.1f} MiB of every kind "
            "resident, {:.1f} at the most since it started{}\n",
            Rtx::mebibytes(memory.anonymousBytes()), Rtx::mebibytes(memory.mAnonymousElsewhere),
            memory.mElsewhereIs == MemoryHeld::Elsewhere::SwappedOut ? "swapped out" : "committed and not resident",
            Rtx::mebibytes(memory.mResident), Rtx::mebibytes(memory.mResidentMost),
            host.mHeap.has_value() ? "; " + describeHeap(*host.mHeap) : std::string());
    }

    std::string describeTraffic(
        const std::string_view lead, const Rtx::ResidencyTotals& residency, const Rtx::DeviceTraffic& device)
    {
        if (residency == Rtx::ResidencyTotals{} && device == Rtx::DeviceTraffic{})
            return {};
        return std::format(
            "{} over {} frames: residency issued {} ops, uploaded {:.1f} MiB, {:.1f} of it a level that had stood, "
            "copied {:.1f} MiB, built {} triangles and copied {} structures tight, with {} blocks refused and {} "
            "drains given up, {} frames waiting on another scene; the host staged {:.1f} MiB for buffers and {:.1f} "
            "MiB for images, and read back {:.1f} MiB\n",
            lead, residency.mFrames, residency.mOpsIssued, Rtx::mebibytes(residency.mBytesUploaded),
            Rtx::mebibytes(residency.mBytesUploadedAgain), Rtx::mebibytes(residency.mBytesCopied),
            residency.mTrianglesBuilt, residency.mTightCopies, residency.mBlocksRefused, residency.mDrainsAbandoned,
            residency.mDrainWaitFrames, Rtx::mebibytes(device.mBufferBytes), Rtx::mebibytes(device.mImageBytes),
            Rtx::mebibytes(device.mReadBackBytes));
    }

    std::string describeStore(const std::string_view lead, const ContentStore::Stats& store)
    {
        if (store.mFound + store.mMissed + store.mWritten + store.mDropped + store.mRefused == 0)
            return {};
        return std::format(
            "{} found {} entries and read {:.1f} MiB of them, missed {}, wrote {} of {:.1f} MiB, dropped {} and "
            "refused {}\n",
            lead, store.mFound, Rtx::mebibytes(store.mReadBytes), store.mMissed, store.mWritten,
            Rtx::mebibytes(store.mWrittenBytes), store.mDropped, store.mRefused);
    }

    std::string describeSpent(const std::string_view lead, const Platform::Process::Usage& spent)
    {
        const double seconds = secondsOf(spent.mLived);
        const auto processors
            = [&](const std::chrono::nanoseconds ran) { return seconds > 0.0 ? secondsOf(ran) / seconds : 0.0; };
        using Platform::Process::Usage;
        const auto storage = [&](const std::string_view what, const std::uint64_t Usage::Storage::* const field) {
            return spent.mStorage.has_value()
                ? std::format(", {:.1f} MiB {}", Rtx::mebibytes((*spent.mStorage).*field), what)
                : std::string();
        };
        // Each of the two a system may say without the other: the storage's own traffic stands alone where no call
        // is counted.
        const auto traffic = [&]() -> std::string {
            if (spent.mCalls.has_value())
                return std::format(", read {:.1f} MiB in {} calls{} and wrote {:.1f} MiB in {} calls{}",
                    Rtx::mebibytes(spent.mCalls->mReadBytes), spent.mCalls->mReadCalls,
                    storage("of it from storage", &Usage::Storage::mReadBytes),
                    Rtx::mebibytes(spent.mCalls->mWrittenBytes), spent.mCalls->mWriteCalls,
                    storage("owed to storage", &Usage::Storage::mWrittenBytes));
            if (spent.mStorage.has_value())
                return std::format(", read {:.1f} MiB from storage and owed it {:.1f} MiB",
                    Rtx::mebibytes(spent.mStorage->mReadBytes), Rtx::mebibytes(spent.mStorage->mWrittenBytes));
            return {};
        };
        return std::format(
            "{}, over {:.1f} s: the process kept {:.2f} processors busy, {:.2f} of them in the system, "
            "took {} faults{}{}{}\n",
            lead, seconds, processors(spent.mUser + spent.mSystem), processors(spent.mSystem), spent.mFaults,
            spent.mMajorFaults.has_value() ? std::format(", {} of them waiting on storage", *spent.mMajorFaults) : "",
            traffic(),
            spent.mSwitches.has_value() ? std::format(", and gave the processor up {} times and lost it {}",
                                              spent.mSwitches->mVoluntary, spent.mSwitches->mInvoluntary)
                                        : "");
    }

    std::string describeCounted(const std::string_view lead, const Counters& spent, const CachesHeld& held)
    {
        std::string under;
        if (spent.mMachine.has_value())
            under += describeStalled("  the machine meanwhile", *spent.mMachine);
        under += describeTraffic("  to the device", spent.mResidency, spent.mDevice);
        under += describeTexelReads(spent.mTexelReads);
        if (spent.mStore.has_value())
            under += describeStore("  the content store", *spent.mStore);
        if (!spent.mCaches.mResources.empty() || spent.mCaches.mNavigatorAsks > 0)
            under += "  caches  " + describeCaches(held, spent.mCaches) + '\n';

        // The span is named once, by the process's line or alone above what a system that says no process spent.
        if (spent.mProcess.has_value())
            return describeSpent(lead, *spent.mProcess) + under;
        return under.empty() ? under : std::format("{}:\n", lead) + under;
    }

    std::string describeStalled(const std::string_view lead, const Platform::Process::MachineStalls& stalled)
    {
        // Half of the last digit each figure is written to: under it every one of them reads as nought.
        constexpr std::chrono::microseconds stallShown(500);
        constexpr std::uint64_t swapShown = (std::uint64_t{ 1 } << 20) / 20;
        if (stalled.mMemorySome < stallShown && stalled.mMemoryFull < stallShown && stalled.mStorageSome < stallShown
            && stalled.mStorageFull < stallShown && stalled.mSwappedInBytes < swapShown
            && stalled.mSwappedOutBytes < swapShown)
            return {};
        return std::format(
            "{} stalled {:.3f} s on memory, {:.3f} of it every task, and {:.3f} s on storage, {:.3f} of "
            "it every task, and swapped {:.1f} MiB in and {:.1f} MiB out\n",
            lead, secondsOf(stalled.mMemorySome), secondsOf(stalled.mMemoryFull), secondsOf(stalled.mStorageSome),
            secondsOf(stalled.mStorageFull), Rtx::mebibytes(stalled.mSwappedInBytes),
            Rtx::mebibytes(stalled.mSwappedOutBytes));
    }

    std::string describeTexelReads(const Rtx::TexelReads& reads)
    {
        // Said only where a header was asked at all: a renderer that reads no file through one asks nothing.
        std::uint64_t asked = 0;
        for (const std::uint32_t count : reads.mCounts)
            asked += count;
        if (asked == 0)
            return {};

        std::string out = "  texels asked";
        for (const auto& [why, name] :
            { std::pair{ Rtx::TexelRead::File, "file" }, std::pair{ Rtx::TexelRead::Partner, "partner" },
                std::pair{ Rtx::TexelRead::Preparation, "preparation" } })
            out += std::format("   {} {} ({:.1f} MiB)", name, reads.count(why), Rtx::mebibytes(reads.bytes(why)));
        out += std::format("   chains found whole {}   cancelled {}\n", reads.mChainsFoundWhole, reads.mCancelled);
        return out;
    }

    std::string describePlace(const BenchPlace& place, const FrameUse use)
    {
        std::string out;

        // Each line only where there is something to put in it: a game measuring itself names no view, cell or
        // built scene, and a row of empty quotes and zeroes reads as a measurement of nothing.
        if (!place.mView.empty())
        {
            out += '\n' + place.mView;
            if (!place.mNote.empty())
                out += " — " + place.mNote;

            out += '\n';
        }

        if (!place.mCell.empty())
            out += std::format("  cell {} at {} in {}   {}\n", place.mCell, describeHour(place.mHour), place.mWeather,
                Rtx::describeSceneHeld(place.mHeld.mScene));

        // Under the scene's line, because it is the same fact from the device's side: the line above says what the
        // content came to, this what the card gave up for it, which a card with a small host-visible heap runs out
        // of first.
        const PlaceHeld& held = place.mHeld;
        out += Rtx::describeMemory(held.mDevice);
        if (held.mDriver.has_value())
            out += std::format(
                "  the driver: vram {:.1f} of {:.1f} MiB standing, gtt {:.1f} of {:.1f}, moved out of the device's "
                "reach {:.1f}\n",
                Rtx::mebibytes(held.mDriver->mResidentVram), Rtx::mebibytes(held.mDriver->mTotalVram),
                Rtx::mebibytes(held.mDriver->mResidentGtt), Rtx::mebibytes(held.mDriver->mTotalGtt),
                Rtx::mebibytes(held.mDriver->mResidentCpu));

        if (held.mHost.has_value())
            out += describeHostMemory(*held.mHost);
        if (held.mMachine.mAvailable.has_value() || held.mMachine.mFileCache.has_value())
            out += std::format("  the machine left the process {} and held {} of files' pages\n",
                describeBudget(held.mMachine.mAvailable), describeBudget(held.mMachine.mFileCache));
        out += describeHostHeld(held.mContent);
        out += describeRingStanding(held.mContent.mRing);
        out += describeGameHeld(held.mGame);
        out += describeResidency(place.mPeak.mResidency);

        // How much of the frame hit something is what tells "the cell rendered" from "the camera faced away".
        if (place.mHitPercentLeast.has_value())
            out += std::format("  {:.1f}% of primary rays hit at the least\n", *place.mHitPercentLeast);

        if (place.mOverlap.mFrames > 0)
            out += std::format("  {:.2f} frames in flight at a submit, {} at the least\n", place.mOverlap.getMean(),
                place.mOverlap.mLeast);

        if (use == FrameUse::Looked)
            out += "  not a measurement: this command draws its frames to look at them, and times them as it goes\n";
        if (use == FrameUse::Filmed)
            out += "  not a measurement: this command reads every frame back and writes it, and times them as it "
                   "goes\n";
        out += describeTimings(place.mRows);

        // The device's own account of the same frame, one figure each: six distributions would be a wall, and this
        // row answers which of them is the expensive one. Each figure is the zone's share of the average frame, so
        // a pass that only runs at a crossing says so beside its own share.
        out += describeZones(place.mGpu);
        out += describeCounters(place.mGpu, place.mCounterNames);
        out += describeClock(place.mClock);

        // Under the clock, because it is the other premise every figure above rests on: a place
        // another process drew through is the desktop's reading and not the renderer's.
        out += "  " + describeCard(place.mCard) + '\n';
        out += "  " + describeCounts(place.mThread) + '\n';

        // Only for a route. The worst is the one to read: a crossing is a dropped frame, and an average over six
        // hundred frames of which four were expensive hides exactly the thing.
        if (place.mCrossings.mCount > 0)
            out += std::format("  {} crossings, {} of them rebuilds — {:.0f} ms worst, {:.1f} s over the run{}\n",
                place.mCrossings.mCount, place.mCrossings.mRebuilds, place.mCrossings.mWorstMs,
                place.mCrossings.mTotalMs / 1000.0,
                place.mTravelled < 1.0 ? std::format(", {:.0f}% of the route flown", place.mTravelled * 100.0) : "");

        // The arrivals beside the crossings, at every place: a crossing is a route's, but a mesh arrives wherever an
        // actor walks in, and what the worst frames carried says whether the tail is theirs.
        if (place.mArrivals.mFrames > 0)
            out += std::format(
                "  {} frames extended the scene with {} meshes — {:.1f} ms worst, {:.1f} mean against "
                "the {:.1f} median\n",
                place.mArrivals.mFrames, place.mArrivals.mMeshes, place.mArrivals.mWorstMs, place.mArrivals.getMeanMs(),
                place.at(Rtx::Timing::Frame).mMedian);
        if (const std::span<const WorstFrame> worst = place.mArrivals.mWorst.get(); !worst.empty())
        {
            out += "  worst frames:";
            for (std::size_t at = 0; at < worst.size(); ++at)
                out += std::format("{} {}", at == 0 ? "" : ",", describeWorst(worst[at]));
            out += '\n';
        }

        out += std::format("  {} frames in {:.2f} s — {:.1f} fps, {:.1f} at the 1% low\n", place.mFrames,
            place.mWallSeconds, place.at(Rtx::Timing::Frame).getRate(), place.at(Rtx::Timing::Frame).getLowRate());

        return out;
    }

    std::string describeTotal(std::span<const BenchPlace> places)
    {
        if (places.size() < 2)
            return {};

        std::uint32_t frames = 0;
        double lasted = 0.0;
        for (const BenchPlace& place : places)
        {
            frames += place.mFrames;
            lasted += place.mWallSeconds;
        }

        return std::format("\n{} places, {} frames in {:.1f} s\n", places.size(), frames, lasted);
    }
}
