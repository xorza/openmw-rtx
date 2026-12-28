#include "measurer.hpp"

#include <algorithm>
#include <cassert>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <format>
#include <optional>
#include <span>
#include <string>
#include <system_error>
#include <tuple>
#include <utility>

#include <apps/openmw/mwbase/environment.hpp>
#include <apps/openmw/mwbase/world.hpp>
#include <apps/openmw/mwrender/rtx/rtxrun.hpp>
#include <apps/openmw/mwrender/rtx/run/framereport.hpp>
#include <apps/openmw/mwrender/rtx/world/worldmirror.hpp>
#include <apps/openmw/mwworld/cellstore.hpp>
#include <apps/openmw/mwworld/ptr.hpp>
#include <apps/openmw/mwworld/timestamp.hpp>
#include <apps/openmw/mwworld/worldmodel.hpp>
#include <apps/rtxtool/instruments/cardwatch.hpp>
#include <apps/rtxtool/instruments/framehashes.hpp>
#include <apps/rtxtool/instruments/frametimes.hpp>
#include <apps/rtxtool/instruments/gpuclock.hpp>
#include <apps/rtxtool/instruments/png.hpp>
#include <apps/rtxtool/instruments/reportfile.hpp>
#include <apps/rtxtool/instruments/resourcecaches.hpp>
#include <apps/rtxtool/model/benchrun.hpp>
#include <apps/rtxtool/model/benchspec.hpp>
#include <apps/rtxtool/model/counters.hpp>
#include <apps/rtxtool/model/film.hpp>
#include <apps/rtxtool/model/measurewindow.hpp>
#include <apps/rtxtool/model/placefigures.hpp>
#include <apps/rtxtool/model/placereport.hpp>
#include <apps/rtxtool/model/premises.hpp>
#include <apps/rtxtool/model/runrecord.hpp>
#include <components/crashcatcher/crash.hpp>
#include <components/debug/debuglog.hpp>
#include <components/detournavigator/navigator.hpp>
#include <components/detournavigator/stats.hpp>
#include <components/files/conversion.hpp>
#include <components/misc/result.hpp>
#include <components/platform/heap.hpp>
#include <components/platform/memory.hpp>
#include <components/platform/process.hpp>
#include <components/resource/memoryarbiter.hpp>
#include <components/resource/resourcesystem.hpp>
#include <components/rtx/common/clock.hpp>
#include <components/rtx/options/frameextents.hpp>
#include <components/rtx/renderer/framereport.hpp>
#include <components/rtx/renderer/framespend.hpp>
#include <components/rtx/renderer/renderer.hpp>
#include <components/rtx/renderer/sceneuploader.hpp>
#include <components/rtx/residency/residency.hpp>
#include <components/rtx/world/weather.hpp>

#include "checks.hpp"
#include "stager.hpp"
#include "stopwriter.hpp"

namespace RtxTool
{
    namespace
    {
        /// How long a stop waits on a paused world before it gives up, in seconds of world: what the session can
        /// lift, a menu, lifts within a frame or two, so a pause that outlasts a hundred times that is one it cannot.
        constexpr float sPauseSeconds = 2.0f;

        /// What the game holds beside the renderer now: a walk of every cell store it made.
        GameHeld readGameHeld()
        {
            GameHeld held;
            MWWorld::WorldModel& model = *MWBase::Environment::get().getWorldModel();
            model.forEachLoadedCellStore([&](const MWWorld::CellStore& store) {
                held.mLoadedCells += store.getState() == MWWorld::CellStore::State_Loaded ? 1 : 0;
                held.mPreloadedCells += store.getState() == MWWorld::CellStore::State_Preloaded ? 1 : 0;
            });
            return held;
        }
    }

    Measurer::Measurer(const SessionRequest& request, RunRecord& record)
        : mRequest(request)
        , mRecord(record)
        , mProfiling(request.mPerfControl)
    {
    }

    void Measurer::reserve(const std::span<const Stop> stops)
    {
        // Reserved once at the longest stop's length, so no measured frame grows a vector. A window that runs until
        // it is closed is not a benchmark, and room for its "length" is thirty gigabytes a row.
        std::uint32_t longest = 0;
        for (const Stop& stop : stops)
        {
            assert(!stop.mSchedule.mHeld.has_value() && "a stop's length read before the session settled it");
            if (!stop.mSchedule.mSpec.mRun.isUntilClosed())
                longest = std::max(longest, stop.mSchedule.mSpec.getMeasured(worldStep(mRequest.mStep)));
        }

        mProgress.mSamples.reserve(longest);
        mProgress.mGpu.reserve(longest);
    }

    void Measurer::begin(const Stop& stop, const WorldStands stands)
    {
        assert(mClosed && "a stop begun over one neither finished nor left");
        mClosed = false;

        // First, because everything below writes into it: one object, so a field added is reset here.
        mProgress.restart();
        assert(!stop.mSchedule.mHeld.has_value() && "a stop begun before the session settled its length");

        const float step = worldStep(mRequest.mStep);
        mProgress.mWindow = MeasureWindow(stop.mSchedule.mSpec.getWarmup(step),
            BenchSpan::seconds(sPauseSeconds).getFrames(step), mRequest.mPlayed, stands);
        // A failure ended the run before a stop could follow it, where it still does (`WhenAStopFails`).
        mFailure.clear();
        mProgress.mPlace.mView = stop.mPlace.mName;
        mProgress.mPlace.mCell = stop.mPlace.mStand.mCell.getSpelling();
        mProgress.mPlace.mNote = stop.mPlace.mNote;

        // Before the place's frames, so the first measured one pays no open.
        mProfiling.open();
    }

    Measurer::Verdict Measurer::frame(const Stop& stop, const MWRender::FrameContext& context,
        const MWRender::FrameReport& report, const bool arrived)
    {
        Rtx::Renderer& renderer = context.mBackend;
        const double frameMs = report.mSpend.at(Rtx::Timing::Frame);
        const float step = worldStep(mRequest.mStep);
        const std::uint32_t measured = stop.mSchedule.mSpec.getMeasured(step);
        mMeasuredSpan.reset();

        // Counted at the frame the run traced and never at the frame the device answered for it: a result comes back
        // one frame later or two, so counting results would put two runs of one build at different points of the
        // sequence and pair one frame's scene with another's picture. What the device answered is taken in below.
        const MeasureWindow::Taken taken = mProgress.mWindow.take(WindowFrame{
            // The stager's own hold is the wait, which the window counts as one; a pause is anything else.
            .mPaused = report.mPaused && Staging::pausedBeyondHold(),
            .mLack = report.lack(),
            .mArrivedMeshes = report.mUpload.mArrivedMeshes,
            .mCell = MWBase::Environment::get().getWorld()->getPlayerPtr().getCell(),
            .mRebuilt = report.mUpload.mKind == Rtx::SceneUpload::Kind::Rebuilt,
            .mSpend = report.mSpend,
        });
        const MeasureWindow& window = mProgress.mWindow;
        // Every frame of the stop, its wait among them, which is where a residency's most stands.
        mProgress.mPlace.mPeak.mResidency.take(report.mResidency, report.mUpload.mLack);

        if (taken.mOpened)
        {
            // Said where it happened, so a run that took longer to arrive than it was asked to
            // says why. Nothing for a world that stood whole on its first frame.
            if (window.getWaited() > 1)
                mRecord.note(std::format("{}: the world stood whole on its frame {}, and the warm-up ran {} after it\n",
                    stop.mPlace.mName, window.getWaited(), window.getWarmup()));
            if (window.getWarmedPaused() > 0)
                mRecord.note(
                    std::format("{}: the world stood paused on {} frames ahead of the measurement, held by {}\n",
                        stop.mPlace.mName, window.getWarmedPaused(), mProgress.mPausedBy));

            // Sampled through the measured frames and not at their ends: the ends of a place agree to within a
            // couple of per cent while the card moves a fifth of its clock between them. Asked for and not opened
            // here: the worker begins the window on its next turn, so this frame pays one store and no driver
            // call (`CardWatch::start`).
            mCardWatch.start();
            mCounters.start();
            mProfiling.enable();

            // The backend's number of the first measured frame: what says of a result that comes
            // back later whether the frame it answers for was measured.
            mProgress.mFirstMeasured = report.mFrame;
        }

        if (report.mResult.has_value())
            answered(stop, *report.mResult, renderer);
        if (!mFailure.empty())
            return Verdict::Failed;

        // Named once, on the first paused frame ahead of the measurement, for its note and its failure.
        if (taken.mFirstPause)
            mProgress.mPausedBy = Staging::describePause();

        switch (taken.mOutcome)
        {
            case MeasureWindow::Outcome::Measured:
                mMeasuredSpan = taken.mClosed;
                break;
            case MeasureWindow::Outcome::Ahead:
                return Verdict::Going;
            case MeasureWindow::Outcome::Stalled:
                mFailure = std::format(
                    "the world of {} did not stand whole through {} frames: {}, and the last {:.1f} s brought it no "
                    "nearer",
                    stop.mPlace.mName, window.getWaited(), describeUnstood(window.getUnstood()),
                    window.getStalledMs() / 1000.0);
                return Verdict::Failed;
            case MeasureWindow::Outcome::PausedTooLong:
                mFailure = std::format("the world stood paused through {} frames ahead of {}, held by {}",
                    window.getWarmedPaused(), stop.mPlace.mName, mProgress.mPausedBy);
                return Verdict::Failed;
        }

        // A window that runs until it is closed is looked at and not measured: nothing reads its
        // figures, and every series kept for it grew for as long as the window stood open.
        if (stop.mSchedule.mSpec.mRun.isUntilClosed())
            return Verdict::Going;

        mProgress.mSamples.add(taken.mClosed.mSpend);
        mProgress.mPlace.mArrivals.add(taken.mClosed.mArrived, taken.mClosed.mSpend);
        mProgress.mWallMs += frameMs;

        // A measured frame of a paused world is a frame of something else, and nothing in a report says so. A menu
        // a script opens (M[FR]'s hotkey notice), the console, a message box and a script's own tag pause it;
        // `Staging::closeMenus` closes the first kind. Not in a session somebody plays, whose pauses are theirs.
        if (report.mPaused && !mRequest.mPlayed && Staging::pausedBeyondHold() && mProgress.mPausedFrames++ == 0)
            mProgress.mPausedBy = Staging::describePause();

        // Counted here and not where the route moved, because a crossing is a dropped frame and only here is what it
        // dropped known (`MeasureWindow::Taken::mClosedCrossing`). The whole frame goes in as the read, because the
        // game gives no split: the ring arrives on the loading threads.
        if (taken.mClosedCrossing.has_value())
            mProgress.mPlace.mCrossings.add(*taken.mClosedCrossing, taken.mClosed.mSpend.at(Rtx::Timing::Frame));

        const std::uint32_t drawn = taken.mDrawn;

        // Numbered here, where the frame is traced, for `writeFilmFrame` to find when its picture
        // comes back.
        if (const std::optional<Actions::Film>& film = stop.mActions.mFilm; film.has_value())
        {
            Crash::contract(mProgress.mFilmPending < mProgress.mFilmFrames.size(),
                "more of a film's frames in flight than the ring holds");
            mProgress.mFilmFrames[mProgress.mFilmPending++]
                = Progress::FilmFrame{ .mFrame = report.mFrame, .mNumber = film->mFirst + drawn - 1 };
        }

        // The scene of this frame under the number the backend gave the frame, which is what the
        // picture finds its row by when it comes back. A frame ahead of the measurement has no row.
        if (stop.mActions.mHash)
            mRecord.getHashes().note(stop.mPlace.mName, drawn, report.mFrame,
                mDigester.digest(context.mMirror.getScene(), &report.mConstants));

        return drawn < measured && !arrived ? Verdict::Going : Verdict::Ended;
    }

    void Measurer::answered(const Stop& stop, const Rtx::FrameResult& finished, Rtx::Renderer& renderer)
    {
        // The first failure is the one the run ends on: a stop's drain answers for frames after a frame that
        // stopped it, and a later frame that stored one would say another frame's count, with nothing kept.
        if (!mFailure.empty())
            return;

        if (std::optional<std::string> stopping = mRequest.stopAt(finished); stopping.has_value())
        {
            mFailure = std::move(*stopping);
            writeNotFiniteFrame(renderer);
            return;
        }

        // A frame ahead of the measurement: its picture has no row and its figures are nobody's.
        if (!mProgress.mWindow.isOpen() || stop.mSchedule.mSpec.mRun.isUntilClosed()
            || finished.mFrame < mProgress.mFirstMeasured)
            return;

        const Rtx::FrameExtents extents = renderer.getExtents();
        mProgress.mReconstruction = finished.mReconstruction;
        mProgress.mPlace.mOverlap.add(finished.mInFlight);
        mProgress.mGpu.add(finished.mGpu.spans(), finished.mGpu.counterNames(), finished.mGpu.counters());
        mProgress.mNotFinite.add(finished.mNotFinite);

        // A frame that held, and no other: a run with no hold has no reading to summarise, and a
        // loop that left nothing behind is a frame `QueueHeld` counts as unheld.
        if (finished.mHeldMs > 0.0)
            mProgress.mHold.add(finished.mHeldMs);

        const double traced = static_cast<double>(extents.mRenderWidth) * extents.mRenderHeight;
        if (traced > 0.0)
        {
            const double percent = static_cast<double>(finished.mHits) / traced * 100.0;
            std::optional<double>& least = mProgress.mPlace.mHitPercentLeast;
            least = std::min(least.value_or(percent), percent);
        }

        if (stop.mActions.mHash)
            keepPicture(finished, extents);

        if (stop.mActions.mFilm.has_value())
            writeFilmFrame(stop, finished, extents);
    }

    void Measurer::writeNotFiniteFrame(Rtx::Renderer& renderer)
    {
        const std::optional<Rtx::NotFiniteFrame> kept = renderer.takeNotFiniteFrame();
        if (!kept.has_value())
        {
            mFailure += "; the renderer kept no frame of it";
            return;
        }

        // A folder that could not be made shows as the write's failure, which names the file and the reason.
        std::error_code unmade;
        std::filesystem::create_directories(mRequest.mKeptFrames, unmade);
        const std::filesystem::path file = mRequest.mKeptFrames / std::format("frame-{}-not-finite.txt", kept->mFrame);
        const Result<void, std::string> written = writeReport(file, describeNotFiniteFrame(*kept));
        mFailure += written.isOk()
            ? std::format("; what frame {} held is in {}", kept->mFrame, Files::pathToUnicodeString(file))
            : std::format("; what frame {} held was not written: {}", kept->mFrame, written.error());
    }

    void Measurer::writeFilmFrame(const Stop& stop, const Rtx::FrameResult& finished, const Rtx::FrameExtents& extents)
    {
        Progress::FilmFrames& pending = mProgress.mFilmFrames;
        const auto end = pending.begin() + static_cast<std::ptrdiff_t>(mProgress.mFilmPending);
        const auto found = std::find_if(
            pending.begin(), end, [&](const Progress::FilmFrame& one) { return one.mFrame == finished.mFrame; });
        Crash::contract(found != end, "a film's measured frame came back that `frame` never numbered");

        const std::uint32_t number = found->mNumber;
        std::copy(found + 1, end, found);
        --mProgress.mFilmPending;

        // **A film with a frame missing is a film cut short**: the encoder reads the sequence up to
        // its first gap, so a picture that did not come back ends the run rather than leaving one.
        if (finished.mPixels.empty())
        {
            mFailure = std::format("frame {} of the film came back without its picture", number);
            return;
        }

        const Result<void, std::string> written = writePng(stop.mActions.mFilm->mDirectory / frameName(number),
            extents.mOutputWidth, extents.mOutputHeight, finished.mPixels);
        if (!written.isOk())
            mFailure = std::format("frame {} of the film: {}", number, written.error());
    }

    void Measurer::keepPicture(const Rtx::FrameResult& finished, const Rtx::FrameExtents& extents)
    {
        if (finished.mPixels.empty())
            return;

        const std::optional<FrameHashes::Pictured> row = mRecord.getHashes().picture(finished);
        if (!row.has_value() || mRequest.mPictures.empty())
            return;

        const Result<void, std::string> written
            = writePng(mRequest.mPictures / std::format("{}-{}.png", row->mView, row->mFrame), extents.mOutputWidth,
                extents.mOutputHeight, finished.mPixels);
        if (!written.isOk() && mFailure.empty())
            mFailure = written.error();
    }

    std::optional<std::uint32_t> Measurer::probeSample(const Stop& stop) const
    {
        const std::optional<std::uint32_t> from = mProgress.mWindow.getMeasuredFrom();
        if (!stop.mSchedule.mFrozen || stop.mSchedule.getRoute() != nullptr || !stop.mActions.mHash
            || mProgress.mReconstruction.mJitter || !from.has_value())
            return std::nullopt;

        // In the stop's own time, as `Session::getSampleFrame` numbers it: from the frame after the whole world.
        return stop.mSchedule.mSampleOffset + (*from - mProgress.mWindow.getStoodAt());
    }

    void Measurer::probe(const Stop& stop, Rtx::Renderer& renderer, const std::uint64_t submitted)
    {
        bool met = false;
        while (const std::optional<Rtx::FrameResult> finished = renderer.finishFrame())
        {
            if (finished->mFrame != submitted)
                continue;

            met = true;
            Crash::contract(finished->mDigest.has_value(), "a still's probe came back without its digest");

            // The same frame, traced again after the last measured one with the first one's sample, so its surface
            // and motion cannot move unless the code under them did. The build pins the float arithmetic the
            // driver's second code could otherwise take apart, so a moved probe was traced on a swapped code
            // computing a division, a root or a transcendental differently, and the stop's frames are then two
            // codes' and no reference.
            const std::optional<bool> moved = mRecord.getHashes().probeMoved(stop.mPlace.mName, *finished->mDigest);
            Crash::contract(moved.has_value(), "a still's probe with no first frame of its stop to hold it against");
            if (*moved)
            {
                const std::string why = std::format(
                    "the driver's code changed during {}: its probe's depth or motion moved", stop.mPlace.mName);
                Log(Debug::Error) << "Ray tracing session: " << why;
                mRecord.note(why + '\n');
                mRecord.fail();
            }
        }

        // A probe that compared nothing reads as one that stood: the frame asked for is among those drained.
        Crash::contract(met, "a still's probe never came back from the ring");
    }

    void Measurer::leave(const MWRender::FrameContext& context)
    {
        mClosed = true;

        // What the window's opening started, where it opened (`frame`): a card watch, the counters and the profile
        // left running would run through the stop after, whose own window starts them again.
        if (mProgress.mWindow.isOpen())
        {
            mProfiling.disable();
            std::ignore = mCounters.stop();
            std::ignore = mCardWatch.stop();
        }
        mTexturesRefused = context.mMirror.getScene().refusals().count(Rtx::Refused::Texture);
    }

    BenchPlace Measurer::finish(const Stop& stop, const MWRender::FrameContext& context,
        const MWRender::FrameReport& report, const float travelled, StopWriter& writer)
    {
        Rtx::Renderer& renderer = context.mBackend;
        const float step = worldStep(mRequest.mStep);

        mClosed = true;
        mProfiling.disable();
        BenchPlace& place = mProgress.mPlace;
        place.mThread = mCounters.stop();

        const CardWindows card = mCardWatch.stop();
        place.mClock = card.mPlace.mClock;
        place.mCard = card.mPlace.mShare;

        // What the window before answered is said once, for the first place: a desktop that was drawing while the
        // run loaded was caught in nearly every sample, and every place's own line reads against it.
        if (!mBeforeSaid && card.mBefore.mViewed)
            mRecord.note(std::format("before the first stop, {}\n", describeCard(card.mBefore)));
        mBeforeSaid = true;

        // The crossing the stop's last frame saw, which no frame after it closes: at the last frame's own time, the
        // span the move was made in, where every other crossing is read in the span after (`frame`).
        if (const std::optional<bool> rebuilt = mProgress.mWindow.takePendingCrossing(); rebuilt.has_value())
            place.mCrossings.add(*rebuilt, report.mSpend.at(Rtx::Timing::Frame));

        const Rtx::FrameExtents extents = renderer.getExtents();

        // The last frames' answers are still on the queue: waited out here, where a drain is a
        // stop's to pay and never a frame's, so every measured frame's figures and picture are in
        // the place they belong to.
        while (const std::optional<Rtx::FrameResult> finished = renderer.finishFrame())
            answered(stop, *finished, renderer);

        // Drained, so a film frame still numbered is one whose picture will not come: the film
        // stops at that gap, and the run that made it may not end as though it had not.
        if (stop.mActions.mFilm.has_value() && mProgress.mFilmPending > 0 && mFailure.empty())
            mFailure = std::format("{} of the film's last frames never came back", mProgress.mFilmPending);

        if (mProgress.mPausedFrames > 0)
        {
            // The same guard over the measured frames, where a pause is no longer the world
            // arriving but the figures of a world standing still.
            const std::string why = std::format("the world stood paused on {} of {} measured frames of {}, held by {}",
                mProgress.mPausedFrames, mProgress.mSamples.size(), stop.mPlace.mName, mProgress.mPausedBy);
            Log(Debug::Error) << "Ray tracing session: " << why;
            mRecord.note(why + '\n');
            mRecord.fail();
        }

        if (mRecord.empty())
        {
            // What only a frame says, taken at the first stop (`RunRecord::begin` took the rest): a bench's stops
            // override none of the upscaling, reconstruction and exposure, so the first stop's are the run's;
            // another command's may, and its header says the first stop's. The upscaling is the last measured
            // frame's own answer, the pair the renderer resolved, not the renderer's mode alone.
            BenchHeader& header = mRecord.getHeader();
            header.mExtents = extents;
            header.mReconstruction = mProgress.mReconstruction;
            header.mValidating = renderer.isValidating();
            header.mIdentity.mDevice = renderer.describeCard();
            header.mMeasured = stop.mSchedule.mSpec.getMeasured(step);
            header.mWarmup = stop.mSchedule.mSpec.getWarmup(step);
        }

        // Summarised ahead of the writer, whose checks read the zones, and kept for the place.
        const std::span<const GpuZone> zones = mProgress.mGpu.summariseZones();

        writer.write(context, report, stop.mActions,
            StopFacts{
                .mSamples = mProgress.mSamples,
                .mCrossings = place.mCrossings,
                .mStand = stop.mPlace.mStand,
                .mWeather = stop.mPlace.mSky.mWeather,
                .mOverlap = place.mOverlap,
                .mZones = zones,
                .mHold = mProgress.mHold,
                .mHoldAskedMs = mRequest.mSetup.mRun.mProfile.mStressOverlapMs,
                .mNotFinite = mProgress.mNotFinite,
                .mTexturesRefusedBefore = mTexturesRefused,
            },
            mRecord, mRecord.getShelf());
        mTexturesRefused = context.mMirror.getScene().refusals().count(Rtx::Refused::Texture);

        // The hour and the sky of one moment, the stop's last frame, so a stop the sky turned over is not reported
        // at its closing hour under its opening sky.
        const MWBase::World& world = *MWBase::Environment::get().getWorld();
        place.mHour = world.getTimeStamp().getHour();
        const std::optional<Rtx::Weather> weather = Rtx::weatherOfScriptId(world.getCurrentWeatherScriptId());
        place.mWeather = weather.has_value() ? Rtx::nameOf(*weather) : std::string_view();
        place.mFrames = mProgress.mSamples.size();
        place.mWallSeconds = mProgress.mWallMs / 1000.0;
        for (std::size_t at = 0; at < Rtx::sTimingCount; ++at)
            place.mRows[at] = summarise(mProgress.mSamples.mRows[at]);
        place.mTravelled = travelled;

        // **Every figure of the place's end read together and timed**, since a flight that goes on from this stop
        // pays the reading ahead of its first frame.
        const std::chrono::steady_clock::time_point sampling = std::chrono::steady_clock::now();
        const GameCaches caches = readGameCaches(
            context.mResources, MWBase::Environment::get().getWorld()->getNavigator()->getStats().mUpdater);
        Resource::MemoryArbiter& arbiter = context.mResources.getMemoryArbiter();
        PlaceHeld& held = place.mHeld;
        held.mScene = renderer.getSceneStats();
        held.mDevice = renderer.getMemoryReport();
        held.mDriver = Platform::Process::driverMemory();
        held.mContent = context.mMirror.getContentMemory();
        held.mGame = readGameHeld();
        held.mCaches = caches.mHeld;
        if (const std::optional<Platform::Process::MemoryHeld> memory = Platform::Process::memoryHeld();
            memory.has_value())
            held.mHost = HostMemory{ .mMemory = *memory, .mHeap = Platform::heapHeld() };
        held.mMachine = MachineMemory{ .mAvailable = arbiter.getAvailable(), .mFileCache = Platform::fileCache() };
        place.mPeak.mSystemRead = arbiter.takeSlowestRead();
        place.mCounted = Counters{ .mProcess = Platform::Process::usage(),
            .mMachine = Platform::Process::machineStalls(),
            .mCompactionStalls = Platform::Process::compactionStalls(),
            .mTexelReads = report.mWalked.mSession.getTexelReads(),
            .mResidency = context.mResidencyTotals,
            .mDevice = renderer.getTraffic(),
            .mStore = report.mWalked.mStore,
            .mCaches = caches.mAsked };
        place.mSampleMs = Rtx::since(sampling, std::chrono::steady_clock::now());
        place.mGpu.assign(zones.begin(), zones.end());
        place.mCounterNames.assign(mProgress.mGpu.counterNames().begin(), mProgress.mGpu.counterNames().end());

        return std::move(place);
    }
}
