#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include <apps/openmw/mwrender/rtx/rtxrun.hpp>
#include <apps/rtxtool/instruments/cardwatch.hpp>
#include <apps/rtxtool/instruments/frametimes.hpp>
#include <apps/rtxtool/instruments/gpuclock.hpp>
#include <apps/rtxtool/instruments/threadcounters.hpp>
#include <components/misc/result.hpp>
#include <components/platform/heap.hpp>
#include <components/platform/process.hpp>
#include <components/rtx/frame/frameextents.hpp>
#include <components/rtx/frame/reconstruction.hpp>
#include <components/rtx/frame/upscale.hpp>
#include <components/rtx/mirror/contentmemory.hpp>
#include <components/rtx/preprocess/texelreads.hpp>
#include <components/rtx/renderer/framereport.hpp>
#include <components/rtx/renderer/framespend.hpp>
#include <components/rtx/renderer/memoryreport.hpp>
#include <components/rtx/renderer/renderer.hpp>
#include <components/rtx/renderer/scenestats.hpp>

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
        static constexpr std::size_t sKept = 3;
        std::array<WorstFrame, sKept> mWorst{};
        std::size_t mWorstCount = 0;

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

    /// What one place came to.
    /// What the game holds beside the renderer at a place's end: its cell stores loaded and preloaded, which none is
    /// let go of once loaded, and how many looks for room in the caches' budget found everything in use since the run
    /// began (`Resource::CacheBudget::getStarvedLooks`).
    struct GameHeld
    {
        std::uint32_t mLoadedCells = 0;
        std::uint32_t mPreloadedCells = 0;
        std::uint64_t mStarvedLooks = 0;
    };

    /// What the process held of the system's memory as a place ended, and what of it the heap's allocator held, where
    /// it says: on a machine short of memory what it holds the system takes from everything else, and the heap's free
    /// share says whether it is data or what the allocator kept of what was freed.
    struct HostMemory
    {
        Platform::Process::AnonymousMemory mAnonymous{};
        std::optional<Platform::HeapHeld> mHeap{};

        std::uint64_t anonymousBytes() const { return mAnonymous.mResident + mAnonymous.mNotResident; }
    };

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

        /// What fraction of primary rays hit something, as a percentage. A place profiled facing a
        /// wall is fast and means nothing, and this is what says so without opening a window.
        double mHitPercent = 0.0;

        Crossings mCrossings;

        Arrivals mArrivals;

        Overlap mOverlap;

        /// How far along its route the camera got, as a fraction. One where it arrived or flew no
        /// route, and less where the run ended first — a route flown too slowly to finish is
        /// measuring a shorter journey than it reads as.
        double mTravelled = 1.0;

        Rtx::SceneStats mScene;

        /// What the device gave up for that scene, per heap. A place and not a run: allocators reserve a
        /// high-water mark, and a route arrives at cells the last one did not.
        Rtx::MemoryReport mMemory;

        /// What the graphics driver held for the process at the same moment, by region, where the system says
        /// (`Platform::Process::driverMemory`): what of the device's memory the driver moved out of its reach.
        std::optional<Platform::Process::DriverMemory> mDriver;

        /// What the content held on the host at the same moment, for the same reason.
        Rtx::ContentMemory mContent;

        /// What every thread asked of the files' headers for their texels since the renderer started, by why.
        Rtx::TexelReads mTexelReads;

        /// The most every frame of the place, its wait among them, came to in residency.
        ResidencyMost mResidency;

        GameHeld mGame;

        /// What the process held of the system's memory as the place ended, or nothing where the system does not say.
        std::optional<HostMemory> mHost;

        /// **What the process took of the machine from its start to the place's end**, and what the machine's tasks
        /// stalled on from its own: counts that only grow, so a place's share is its difference from the place
        /// before, its loading with its frames, and the first place's holds the start of the program. Nothing where
        /// the system does not say.
        std::optional<Platform::Process::Usage> mProcess;
        std::optional<Platform::Process::MachineStalls> mMachine;
    };

    /// What every place of a run stood under: the premises every figure rests on, so two records
    /// that are not one run twice cannot be read as an A/B. The report opens with it, and the record
    /// writes it whole.
    struct BenchHeader
    {
        /// Which suite this came from. Empty where the places were named on the command line, and
        /// where the run is the game measuring itself.
        std::string mSuite;

        /// Whether the build keeps its asserts: a debug build's figure is not one to quote.
        bool mAsserts = false;

        /// Whether the command measures at all: `bench` and `film` do; `shot`, `check`, `scene`
        /// and `noise` draw their frames to look at them, and their tables say so.
        bool mMeasures = false;

        /// Whether a frame is hashed or kept as a picture, which a frame time then carries.
        bool mHashed = false;

        /// Whether a stop turns the weather through its frames.
        bool mTurnsWeather = false;

        /// Whether somebody played the session, whose companion maps are the player's —
        /// `SessionRequest::mPlayed`.
        bool mPlayed = false;

        /// The step every frame stood for, or nothing for the wall — `SessionRequest::mStep`.
        std::optional<float> mStep{};

        /// Everything the renderer was made with, as the command stated it: the profile, the mirror's reach, the
        /// step, whether the walks settle, and the budget.
        MWRender::RunSetup mSetup{};

        Rtx::FrameExtents mExtents{};

        /// What put the run's frames back together, as a frame resolved it: whether the denoisers
        /// ran, what upscaled, whether the ray jittered, where the trace drew from and what its
        /// levels were offset by. **Read off a frame and not off the request**, which an upscaler
        /// overrules: under one the ray always jitters.
        Rtx::Reconstruction mReconstruction{};

        std::uint32_t mMeasured = 0;
        std::uint32_t mWarmup = 0;

        /// Whether the layers were running, which is what says a figure is not one to quote.
        bool mValidating = false;

        /// How much of the process's anonymous memory stood on huge pages once the first place had loaded
        /// (`Platform::Process::hugePageShare`), or nothing where the system does not say. On small pages the host's
        /// rows move as a whole run to run (`Platform::Process::restartOnHugePages`), so two records that differ
        /// here are not one run twice.
        std::optional<float> mHugePageShare{};
    };

    /// An hour of Morrowind's day as a person reads it, on a twenty-four hour clock.
    ///
    /// **One spelling, because four places print one.** A bench row, a view listing, the block a
    /// window prints and its title all name the hour a frame stood at, and a row that spelled it
    /// differently would be a row nobody could search for.
    std::string describeHour(float hour);

    /// The minute of the day `hour` is nearest to, in `[0, 1440)`: the one `describeHour` spells,
    /// for the title, which writes it without a string.
    std::int32_t minuteOfDay(float hour);

    /// One place as the report prints it: what it stood in, what it was built out of, the four
    /// distributions, the device's own account, the clock and the frame rate.
    ///
    /// **Built whole and returned rather than streamed**, because the game logs its report and a
    /// table split across log lines by a timestamp apiece is not one. `measured` false is a command
    /// that draws its frames to look at them, whose table says so above it.
    std::string describePlace(const BenchPlace& place, bool measured = true);

    /// What the host holds of the content as the line under a place's heaps says it, the line
    /// whole; nothing where the mirror holds nothing.
    std::string describeHostHeld(const Rtx::ContentMemory& content);

    /// What the game holds beside the renderer as one line, or nothing where it holds no cell.
    std::string describeGameHeld(const GameHeld& game);

    /// What the ring holds against what stands by distance, as one line, or nothing where it holds no placement.
    std::string describeRingStanding(const Rtx::RingStanding& ring);

    /// The asks for the files' headers' texels by why, with their bytes, as one line, or nothing where none was asked.
    std::string describeTexelReads(const Rtx::TexelReads& reads);

    /// A place's residency at its most, one line; nothing for a place that took no frame.
    std::string describeResidency(const ResidencyMost& most);

    /// What the process held of the system's memory, as the line under a place's heaps says it.
    std::string describeHostMemory(const HostMemory& host);

    /// **What the process took over a span**, a line that opens with `lead`, the span's name and the line's indent:
    /// the processors it kept busy, its faults, what its calls read and wrote and what of it reached storage, and its
    /// switches. `spent` is a reading from the process's start, or two readings' difference (`Usage::since`).
    std::string describeSpent(std::string_view lead, const Platform::Process::Usage& spent);

    /// What the machine waited on memory and storage for and swapped between two readings, a line that opens with
    /// `lead`, or nothing where every figure would read as nought: no stall of half a millisecond and no twentieth
    /// of a MiB swapped.
    std::string describeStalled(std::string_view lead, const Platform::Process::MachineStalls& stalled);

    /// The header as the lines the report opens with.
    std::string describeHeader(const BenchHeader& header);

    /// What `wrote` holds as a report says it: the stores in all, and each module's after a colon, with where it
    /// first stored one where the census said.
    std::string describeNotFinite(const Rtx::NotFinite& wrote);

    /// What the renderer kept of a frame that stored a value not finite, as a file says it: the frame, each
    /// image's first texel not finite, and each image's window around the centre a row a line, a texel's four
    /// components apart from the next by a bar, as floats or, for an image of words, as words. A texel past the
    /// frame's edge is a dash.
    std::string describeNotFiniteFrame(const Rtx::NotFiniteFrame& kept);

    /// What a whole run came to, under the places. Empty for a run of one place, which has already
    /// said everything this would.
    std::string describeTotal(std::span<const BenchPlace> places);

    /// **The record a run writes for comparing against the same run on another commit, a line each** (JSON lines):
    /// `{"header": …}` first, then `{"place": …}` as each place was measured, so a long run adds a line a stop and
    /// one that dies has said how far it came (`RunRecord::save`). Each ends in its line break and holds no other.
    ///
    /// Hand-written rather than through a library: this is numbers and the names of places, and the
    /// alternative is a dependency for the sake of a page.
    std::string recordHeaderLine(const BenchHeader& header);
    std::string recordPlaceLine(const BenchPlace& place);
}
