#pragma once

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include <apps/rtxtool/instruments/cardwatch.hpp>
#include <apps/rtxtool/instruments/frametimes.hpp>
#include <apps/rtxtool/instruments/gpuclock.hpp>
#include <apps/rtxtool/instruments/resourcecaches.hpp>
#include <apps/rtxtool/instruments/threadcounters.hpp>
#include <components/platform/heap.hpp>
#include <components/platform/process.hpp>
#include <components/rtx/mirror/cells/contentmemory.hpp>
#include <components/rtx/renderer/framespend.hpp>
#include <components/rtx/renderer/memoryreport.hpp>
#include <components/rtx/renderer/scenestats.hpp>

#include "counters.hpp"
#include "longestkept.hpp"
#include "residencymost.hpp"

namespace RtxTool
{
    /// How many cell boundaries a route crossed, and what the frames that crossed them cost: a count and totals,
    /// since a run of six hundred frames crosses a couple of dozen and percentiles over that say nothing; the worst
    /// one is the frame a player feels. The whole cost is in the `Timing::Frame` row too, as a crossing is the frame
    /// that dropped, and goes in whole because the game gives no split: the ring arrives on the loading threads.
    struct Crossings
    {
        std::uint32_t mCount = 0;

        /// How many of those could not be appended to and cost a full build: the most useful number a route
        /// produces. An append builds the structures the ring brought; a rebuild builds every structure in the scene
        /// and re-describes the append-only texture table. Whether the sweep found anything to drop decides which, so
        /// a town appends and open country rebuilds, an order of magnitude apart.
        std::uint32_t mRebuilds = 0;

        double mWorstMs = 0.0;
        double mTotalMs = 0.0;

        /// Counts one crossing, from what the frame that crossed took.
        void add(bool rebuilt, double frameMs)
        {
            ++mCount;
            mRebuilds += rebuilt ? 1u : 0u;
            mTotalMs += frameMs;
            mWorstMs = std::max(mWorstMs, frameMs);
        }
    };

    /// One frame of a run, kept for the report because it was among the worst: how long it took,
    /// how many meshes its upload built structures for, and where the time went.
    struct WorstFrame
    {
        std::uint32_t mArrivedMeshes = 0;

        /// Where the time went, `Timing::Frame` the whole of it.
        Rtx::FrameSpend mSpend;

        double getFrameMs() const { return mSpend.at(Rtx::Timing::Frame); }
    };

    /// The frames whose upload extended the scene — a cell handed over, an actor entering with a mesh nobody wore —
    /// and what they cost beside the rest, with the worst frames of the run whatever they carried. Says whether the
    /// tail is the arrivals': a structure built on the frame's own queue is paid by the frame that needed it.
    struct Arrivals
    {
        /// Frames whose upload extended or rebuilt the scene, and the meshes they brought.
        std::uint32_t mFrames = 0;
        std::uint32_t mMeshes = 0;

        /// What those frames came to.
        double mWorstMs = 0.0;
        double mSumMs = 0.0;

        /// The worst frames of the run, longest first, arrivals or not.
        LongestKept<WorstFrame, 3> mWorst;

        void add(std::uint32_t arrivedMeshes, const Rtx::FrameSpend& spend);

        double getMeanMs() const { return mFrames == 0 ? 0.0 : mSumMs / mFrames; }
    };

    /// How many frames the ring held at each submit over a run — `FrameResult::mInFlight`. The
    /// least and the mean, because the figure is one or two: a place that stands still holds the
    /// same number on every frame, and a route that drained the ring for an arrival holds one on
    /// that frame and two on the rest.
    struct Overlap
    {
        std::uint32_t mLeast = 0;
        std::uint32_t mFrames = 0;
        double mSum = 0.0;

        void add(std::uint32_t inFlight)
        {
            mLeast = mFrames == 0 ? inFlight : std::min(mLeast, inFlight);
            ++mFrames;
            mSum += inFlight;
        }

        double getMean() const { return mFrames == 0 ? 0.0 : mSum / mFrames; }
    };

    /// What the hold's own clock said on each frame of a run that held — `FrameResult::mHeldMs`.
    /// The shortest and the longest, because the question is whether every frame held for as long
    /// as asked, and the longest is where a stall inside the loop shows.
    struct HoldTimes
    {
        double mShortestMs = 0.0;
        double mLongestMs = 0.0;
        std::uint32_t mFrames = 0;

        void add(double heldMs)
        {
            mShortestMs = mFrames == 0 ? heldMs : std::min(mShortestMs, heldMs);
            mLongestMs = std::max(mLongestMs, heldMs);
            ++mFrames;
        }

        /// Whether each of `frames` frames held for `askedMs` at the least: one that left no reading is one that
        /// did not hold, and a run of no frame held nothing.
        bool heldEvery(double askedMs, std::uint32_t frames) const
        {
            return mFrames == frames && mShortestMs >= askedMs;
        }
    };

    /// What the game holds beside the renderer at a place's end: its cell stores loaded and preloaded, which none is
    /// let go of once loaded.
    struct GameHeld
    {
        std::uint32_t mLoadedCells = 0;
        std::uint32_t mPreloadedCells = 0;
    };

    /// What the process held of the system's memory as a place ended, and what of it the heap's allocator held, where
    /// it says: on a machine short of memory what it holds the system takes from everything else, and the heap's free
    /// share says whether it is data or what the allocator kept of what was freed.
    struct HostMemory
    {
        Platform::Process::MemoryHeld mMemory{};
        std::optional<Platform::HeapHeld> mHeap{};
    };

    /// What the machine had of memory as a place ended, each nothing where the system does not say: what it left the
    /// process at the caches' last tick, the figure their budget was derived from (`Resource::MemoryArbiter`), and the
    /// files' pages it held (`Platform::fileCache`), which a place's reads from storage are read beside.
    struct MachineMemory
    {
        std::optional<std::uint64_t> mAvailable{};
        std::optional<std::uint64_t> mFileCache{};
    };

    /// **What stood as a place ended**, the figures read together: levels, which the place before's say nothing of.
    struct PlaceHeld
    {
        Rtx::SceneStats mScene;

        /// What the device gave up for that scene, per heap. A place and not a run: allocators reserve a
        /// high-water mark, and a route arrives at cells the last one did not.
        Rtx::MemoryReport mDevice;

        /// What the graphics driver held for the process, by region, where the system says
        /// (`Platform::Process::driverMemory`): what of the device's memory the driver moved out of its reach.
        std::optional<Platform::Process::DriverMemory> mDriver;

        /// What the content held on the host.
        Rtx::ContentMemory mContent;

        GameHeld mGame;
        CachesHeld mCaches;

        /// Nothing where the system does not say.
        std::optional<HostMemory> mHost;

        MachineMemory mMachine;
    };

    /// **The most a place came to between its beginning and its end**, which a reading at its end misses.
    struct PlacePeak
    {
        /// Over every frame of the place, its wait among them.
        ResidencyMost mResidency;

        /// The slowest read of the system's memory since the place before (`Resource::MemoryArbiter::
        /// takeSlowestRead`): a read the caches' budget waits on, which walks the heap under its locks.
        std::chrono::nanoseconds mSystemRead{};
    };

    /// What one place came to.
    struct BenchPlace
    {
        std::string mView;
        std::string mCell;
        std::string mNote;

        /// The hour and the sky it stood under. Reported because they are most of what a frame
        /// costs: a low sun makes every shadow ray long and grazing, an overcast takes the sun out
        /// of half the frame, and two rows under different conditions are not comparable.
        float mHour = 12.0f;
        std::string mWeather;

        std::uint32_t mFrames = 0;
        double mWallSeconds = 0.0;

        /// The whole per-frame cost and the three shares of it worth telling apart, indexed by
        /// `Timing` — which is where the four are named and where a fifth would be.
        std::array<FrameTimes, Rtx::sTimingCount> mRows;

        const FrameTimes& at(const Rtx::Timing timing) const { return mRows[indexOf(timing)]; }
        FrameTimes& at(const Rtx::Timing timing) { return mRows[indexOf(timing)]; }

        /// What the device itself says each stretch of the frame cost, most expensive first. Empty
        /// where the device cannot write timestamps.
        std::vector<GpuZone> mGpu;

        /// What the device called each counter its zones read (`GpuZone::mCounters`), or nothing
        /// where the run read none (`--counters`).
        std::vector<std::string> mCounterNames;

        /// What the card was clocked at through the place's measured frames: the range and the mean
        /// `CardWatch` sampled. Every GPU figure above is at that clock, and two runs taken at
        /// different ones are not an A/B.
        GpuClock mClock;

        /// Who held the card through the place's measured frames. A place another process drew
        /// through carries that process's frames in every row above, and this is the line that
        /// says so.
        CardShare mCard;

        /// What the processor counted of the frame thread through the place's measured frames: the
        /// state the host rows above ran in.
        ThreadCounts mThread;

        /// What fraction of primary rays hit something on the measured frame where the fewest did, as a percentage, or
        /// nothing where no frame answered. A place whose camera faced nothing is fast and means nothing, and this is
        /// what says so without opening a window: the least, since a route may turn away for a part of it.
        std::optional<double> mHitPercentLeast;

        Crossings mCrossings;

        Arrivals mArrivals;

        Overlap mOverlap;

        /// How far along its route the camera got, as a fraction. One where it arrived or flew no
        /// route, and less where the run ended first — a route flown too slowly to finish is
        /// measuring a shorter journey than it reads as.
        double mTravelled = 1.0;

        /// **Three kinds of figure, each apart** (`docs/architecture.md`, "A place's figures are what stood, the most
        /// and what was spent"): what stood at its end, the most it came to on the way, and every count that only
        /// grows as it stood at its end. What the place spent is the counts' difference from the place before's, its
        /// loading with its frames, and the first place's from the program's start, which the run that holds both
        /// takes (`RunRecord::spentAt`).
        PlaceHeld mHeld;
        PlacePeak mPeak;
        Counters mCounted;

        /// How long reading the three took at the place's end, in milliseconds: a flight that goes on from the place
        /// before pays it ahead of its first frame.
        double mSampleMs = 0.0;
    };
}
