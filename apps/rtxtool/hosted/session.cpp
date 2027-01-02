#include "session.hpp"

#include <algorithm>
#include <cassert>
#include <chrono>
#include <cstddef>
#include <exception>
#include <format>
#include <iterator>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <apps/openmw/mwbase/environment.hpp>
#include <apps/openmw/mwbase/statemanager.hpp>
#include <apps/openmw/mwbase/windowmanager.hpp>
#include <apps/openmw/mwbase/world.hpp>
#include <apps/openmw/mwrender/rtx/rtxrenderer.hpp>
#include <apps/openmw/mwrender/rtx/rtxstart.hpp>
#include <apps/openmw/mwworld/datetimemanager.hpp>
#include <apps/rtxtool/model/exitstatus.hpp>
#include <apps/rtxtool/model/finding.hpp>
#include <apps/rtxtool/model/placefigures.hpp>
#include <apps/rtxtool/model/placereport.hpp>
#include <apps/rtxtool/model/stopdescription.hpp>
#include <components/common/bytes/mebibytes.hpp>
#include <components/common/language/result.hpp>
#include <components/common/time/clock.hpp>
#include <components/crashcatcher/crash.hpp>
#include <components/crashcatcher/crashinstall.hpp>
#include <components/debug/debuglog.hpp>
#include <components/disk/filesystem.hpp>
#include <components/platform/process.hpp>
#include <components/rtx/frame/exposurerule.hpp>
#include <components/startup/logging.hpp>
#include <components/threads/threadsystem.hpp>
#include <components/vitals/board.hpp>
#include <components/vitals/watch/useflags.hpp>

namespace RtxTool {
namespace {
/// What a frame of the run is slow at: a tour's budget is its step, and any other run's is a played game's.
std::chrono::nanoseconds slowFor(const SessionRequest& request) {
    return request.mWatching.has_value()
        ? std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::duration<float>(worldStep(request.mStep)))
        : MWRender::FrameJudge::sSlowPlayed;
}
} // namespace

Session::Session(
    Threads::ThreadSystem& threads,
    Disk::FileSystem& disk,
    const Disk::FileSystem& gameDisk,
    Vitals::Board& board,
    SessionRequest request
)
    : mRequest(std::move(request))
    , mBoard(board)
    , mJudge(threads, gameDisk, board, slowFor(mRequest))
    , mInstalled{ .mSetup = mRequest.rendererSetup(), .mRun = *this }
    , mDisk(disk)
    , mGameDisk(gameDisk)
    , mRecord(threads, disk)
    , mHome(threads, disk, mRequest.mKeys, mRequest.mHomePictures)
    , mMeasurer(threads, disk, gameDisk, mRequest, mRecord)
    , mWriter(disk) {
    if (!mRequest.mAgainst.empty()) {
        mRecord.readReference(mRequest.mAgainst);
    }
    if (!mRequest.mTraces.empty()) {
        assert(threads.getDeedLog() != nullptr && "a traced run whose threads keep no log");
        mTraces.emplace(*threads.getDeedLog());
    }

    mRecord.begin(
        mRequest, Counters::atStart(Platform::Process::machineStalls(), Platform::Process::compactionStalls())
    );
    // Where the stops are first known: here for a run that states them, so what an earlier run left at their
    // paths is gone before the engine starts, and where the world stands for a tour (`beginStop`).
    if (!mRequest.mPlanWhereTheWorldStands) {
        mRecord.expect(mRequest.mStops, mRequest);
    }
    if (mRequest.mWatching.has_value()) {
        mWatch.emplace(mRequest.mWatching->mPaced, mRequest.mWatching->mExpected);
    }
}

void Session::takeRaised(FindingPlaces& places) {
    mBoard.takeRaised(mRaised);
    mWatch->take(mRaised, places);
}

std::unique_ptr<MWRender::Renderer> Session::createRenderer(const MWRender::RendererSpec& spec) {
    // As `startRenderer` names it for the played game, which this run does not start through.
    Crash::annotate("renderer", MWRender::sRayTracerName);
    auto renderer = std::make_unique<MWRender::RtxRenderer>(spec, &mInstalled);
    mTraced = TracedUnder{ .mExtents = renderer->getExtents(), .mInput = renderer->getUpscalerInput() };
    mRecord.noteTraced(mTraced->mExtents);
    // **Before the first frame**, once the upscaler is made: a frame the upscaler cannot trace would break the
    // reconstruction's contract. The profile first, which a tour's legs are flown at and are not known until
    // its world stands (`beginStop`), where a refusal would come a traced frame too late; then the stops a
    // run states.
    std::optional<std::string> refused = refusalOf(mRequest.mSetup.mRun.mProfile, mTraced->mInput);
    if (!refused.has_value() && !mRequest.mPlanWhereTheWorldStands) {
        refused = adoptStops(mRequest.mStops);
    }
    if (refused.has_value()) {
        throw std::runtime_error("the run cannot be traced: " + *refused);
    }
    mMeasurer.watchCard(renderer->getCardAddress());
    return renderer;
}

std::optional<std::string> Session::adoptStops(std::vector<Stop> stops) {
    assert(mTraced.has_value() && "a run's stops adopted before its renderer was made");
    Result<std::vector<Stop>, std::string> settled
        = settleStops(std::move(stops), mRequest.mSetup.mRun.mProfile, *mTraced);
    if (!settled.isOk()) {
        return settled.error();
    }

    mStops = std::move(settled.value());
    // The renderer keeps room for the modes the stated stops name and no other (`rendererSetup`).
    assert(std::ranges::all_of(mStops, [&](const Stop& stop) {
        const std::vector<Upscaling::Upscale>& reserved = mInstalled.mSetup.mRun.mReservedUpscales;
        return !stop.mSchedule.mUpscale.has_value()
            || std::ranges::find(reserved, *stop.mSchedule.mUpscale) != reserved.end();
    }) && "a stop adopted at a mode the renderer keeps no room for");
    mRecord.reserve(mStops.size());
    mMeasurer.reserve(mStops);
    mSequence.adopted(mStops.size());
    return std::nullopt;
}

const Stop* Session::standingStop() const {
    const std::optional<std::size_t> standing = mSequence.standing();
    return standing.has_value() ? &mStops[*standing] : nullptr;
}

std::optional<float> Session::getFrameStep() const {
    return mRequest.mStep;
}

std::optional<std::filesystem::path> Session::getSavesFolder() const {
    if (mRequest.mSaves.empty()) {
        return std::nullopt;
    }
    return mRequest.mSaves;
}

std::optional<std::filesystem::path> Session::getStoresFolder(const std::filesystem::path& /*cache*/) const {
    return mRequest.mStores;
}

void Session::endedEarly() {
    if (mSequence.isDone() || !quitsAtEnd(mRequest.mPurpose)) {
        return;
    }

    // The engine has stopped, so nothing is asked of it: the record is abandoned as far as the
    // run reached, which writes what was measured and fails the run.
    Log(Debug::Error) << "Ray tracing session: the game ended during stop " << (mSequence.getAt() + 1) << " of "
                      << mStops.size() << ", before the run's last";
    noteFindings();
    mRecord.abandon(mRequest);
    mSequence.abandoned();
}

SessionResult Session::conclude() {
    SessionResult result = mRecord.conclude(mNote.getLeft());
    if (mTraces.has_value()) {
        if (const Result<void, std::string> written = mTraces->write(mDisk, mRequest.mTraces, mGameDisk);
            !written.isOk()) {
            Log(Debug::Error) << "The traces are not all written: " << written.error();
            result.mExitStatus = worseOf(result.mExitStatus, ExitStatus::Failed);
        }
    }
    return result;
}

bool Session::watchesWindow() const {
    return mWatch.has_value() && !mRequest.mSetup.mHeadless;
}

std::string_view Session::describeTitle() {
    const std::string_view note = mNote.describeTitle(mUpscaler);
    const Stop* stop = standingStop();
    if (stop == nullptr) {
        return note;
    }

    mTitle.clear();
    if (mWatch.has_value()) {
        std::format_to(
            std::back_inserter(mTitle), "{} - {} findings - ", stop->mPlace.mName,
            mWatch->getTable().getFindings().size()
        );
    }
    mTitle += note;
    if (mRequest.mPlayed) {
        mWalkers.describe(mTitle);
    }
    return mTitle;
}

void Session::writeSoFar(const Stop& stop) {
    const SessionRequest::Watching& watching = *mRequest.mWatching;
    takeRaised(mNoPlaces);
    std::string text = describeFindings(mWatch->getTable()) + mWatch->getLongest().describe();
    text += std::format("\nflown through {}, stop {} of {}\n", stop.mPlace.mName, mSequence.getAt() + 1, mStops.size());
    mRecord.writeBeside(watching.mFindings, std::move(text));
    mRecord.count(countFindings(mWatch->getTable()));
    mRecord.save(mRequest);
}

void Session::noteFindings() {
    if (!mWatch.has_value()) {
        return;
    }
    takeRaised(mNoPlaces);
    const FindingTable& table = mWatch->getTable();
    mRecord.note(describeFindings(table));
    mRecord.count(countFindings(table));
    if (table.statusUnder(mRequest.mWatching->mFailOn) != ExitStatus::Passed) {
        mRecord.fail();
    }
}

void Session::abandon(const std::string_view why) {
    Log(Debug::Error) << "Ray tracing session: " << why;
    noteFindings();
    mRecord.abandon(mRequest);
    mSequence.abandoned();
    MWBase::Environment::get().getStateManager()->requestQuit();
}

WorldStands Session::standsAt(const Stop& stop) const {
    return stop.mSchedule.mContinues && mSequence.followsMeasured() ? WorldStands::Already : WorldStands::Awaited;
}

void Session::beginStop() {
    // Before the first stop is staged, because staging moves the clock: the game's own speed is
    // what the world's `timescale` stood at when the session began.
    if (!mClock.has_value()) {
        const Result<GameClock, std::string> clock = GameClock::ofTheWorld();
        if (!clock.isOk()) {
            abandon(clock.error());
            return;
        }
        mClock = clock.value();
    }

    // **The stops a tour plans where the world stands**, once, the timescale read, through the door a stated
    // run's came through as the renderer was made (`adoptStops`).
    if (!mSequence.isAdopted()) {
        assert(mRequest.mPlanWhereTheWorldStands && "a run with neither stops adopted nor a plan to make them");
        std::vector<Stop> planned = mRequest.mPlanWhereTheWorldStands(mClock->getOwnScale());
        mRecord.expect(planned, mRequest);
        if (const std::optional<std::string> refused = adoptStops(std::move(planned)); refused.has_value()) {
            abandon("the run cannot be traced: " + *refused);
            return;
        }
        // Nothing to fly ends the run here: a plan asked for was printed and owes no file (`PlansOnly`), and a
        // flight of no stop writes its record all the same, then fails as any run that measured nothing does.
        if (mSequence.isDone()) {
            finish();
            return;
        }

        // **Heard from where the world stands**: what the start raised before is the start's and stands at no place.
        if (mWatch.has_value()) {
            mBoard.takeRaised(mRaised);
        }
    }

    const std::size_t at = mSequence.getAt();
    const Stop& stop = mStops[at];

    // A stop that failed while its world arrived left it held, scripts off among it: let go of before the next stop
    // begins, which would read the scripts as off and never run them again.
    if (mHold.has_value()) {
        Staging::releaseHold(*mHold);
        mHold.reset();
    }

    // **A place the content does not hold is passed over, and the run goes on**: under `Morrowind.esm` alone a
    // run of every view ended at Mournhold and drew none of the seven after it. Whether the run fails for it is
    // the stop's (`WhenAbsent`). A flight that goes on from the stop before is staged by nothing: its world,
    // its sky and its camera are where that stop left them.
    const WorldStands stands = standsAt(stop);
    if (stands == WorldStands::Awaited) {
        const Result<Staging::Hold, std::string> staged = Staging::stage(stop, mRequest, *mClock);
        if (!staged.isOk()) {
            Log(Debug::Warning) << "Ray tracing session: stop " << (at + 1) << " of " << mStops.size()
                                << " passed over: " << staged.error();
            mRecord.skip(stop, staged.error());
            mSequence.passedOver();
            finishIfDone();
            return;
        }
        mHold = staged.value();
    }

    // The world's own clock at the stop's pace, which the engine then advances a frame's step at a time, as a
    // player's game does under a script's `timescale`.
    if (stop.mSchedule.mClockTimes.has_value()) {
        mClock->setScale(mClock->getOwnScale() * *stop.mSchedule.mClockTimes);
    }

    mCamera.begin(stop, *mClock);
    mNote.begin(stop.mPlace, mClock->getFirstDay());
    mReading.reset();
    mMeasurer.begin(stop, stands);
    if (mWatch.has_value()) {
        mWatch->begin(stop, stands);
    }

    mSequence.began();

    const float step = worldStep(mRequest.mStep);
    const std::uint32_t warmup = mMeasurer.getWarmup();
    Log(Debug::Info) << "Ray tracing session: stop " << (at + 1) << " of " << mStops.size() << ", "
                     << (stop.mPlace.mName.empty() ? "unnamed" : stop.mPlace.mName) << " — the world standing whole, "
                     << warmup << (warmup == 1 ? " frame" : " frames") << " warming up, then "
                     << (stop.mSchedule.mSpec.mRun.isUntilClosed()
                                ? std::string("a window until it is closed")
                                : std::to_string(stop.mSchedule.mSpec.getMeasured(step)) + " measured");
}

std::optional<std::uint32_t> Session::getSampleFrame() const {
    const Stop* stop = standingStop();
    if (stop == nullptr) {
        return std::nullopt;
    }

    if (const std::optional<std::uint32_t> probe = mSequence.probeSample(); probe.has_value()) {
        return probe;
    }

    // The wait draws the stop's first sample, which its histories keep nothing of (`beforeFrame`).
    return stop->mSchedule.mSampleOffset + mMeasurer.getSinceWhole().value_or(0);
}

std::uint32_t Session::getAccumulated() const {
    const Stop* stop = standingStop();
    if (stop == nullptr) {
        return 0;
    }

    const std::optional<std::uint32_t> measured = mMeasurer.getMeasuredIndex();
    if (stop->mSchedule.mAccumulate == 0 || !measured.has_value()) {
        return 0;
    }

    // **Counted from the first measured frame**, because the warm-up is the world arriving and
    // the card coming off its idle clock. Averaging those in would put a picture of a
    // half-built cell into the reference.
    return *measured + 1;
}

std::optional<Rtx::ReconstructionRequest> Session::getReconstruction() const {
    const Stop* stop = standingStop();
    return stop != nullptr ? stop->mSchedule.mReconstruction : std::nullopt;
}

std::optional<Rtx::ExposureRule> Session::getExposure() const {
    const Stop* stop = standingStop();
    return stop != nullptr ? stop->mSchedule.mExposure : std::nullopt;
}

std::optional<Upscaling::Upscale> Session::getUpscale() const {
    const Stop* stop = standingStop();
    return stop != nullptr ? stop->mSchedule.mUpscale : std::nullopt;
}

bool Session::wantsSecondWalk() const {
    const Stop* stop = standingStop();
    return stop != nullptr && stop->mActions.walksTwice();
}

bool Session::wantsFrameCopy() const {
    const Stop* stop = standingStop();
    if (stop == nullptr) {
        return false;
    }

    const Actions& actions = stop->mActions;
    return actions.mHash || mHome.wantsPicture();
}

std::optional<Rtx::AirClock> Session::getHeldAir() const {
    // **Until the first counted frame, for the reason the history is forgotten until then**
    // (`beforeFrame`): how many frames a stop opens with is how long the world took to load,
    // and an air that ran through them stood somewhere else in every run.
    const Stop* stop = standingStop();
    if (stop == nullptr || mMeasurer.getSeen() != 0) {
        return std::nullopt;
    }

    return stop->mPlace.mSky.mAir;
}

void Session::beforeFrame() {
    if (mSequence.isDone()) {
        return;
    }

    // A game that has ended cannot be flown any further, and a session that waited for one would wait for ever:
    // every stop after this one is unreachable, so the run says so and stops. The player dying is what ends a
    // game here, which the stager turns god mode on to prevent; this is for whatever else might.
    if (MWBase::Environment::get().getStateManager()->getState() == MWBase::StateManager::State_Ended) {
        abandon(
            std::format(
                "the game ended during stop {} of {}, so no place after it can be reached", mSequence.getAt() + 1,
                mStops.size()
            )
        );
        return;
    }

    if (!Staging::isPlaying()) {
        return;
    }

    if (!mRequest.mPlayed) {
        Staging::closeMenus();
    }

    // A stop that throws as it begins is the run's failure, said once: `Engine::frame` catches what leaves here
    // and goes on, so the stop would begin again on every frame after (with `--perf-control` and nothing reading
    // it, thirty seconds a frame, for ever).
    const Stop* standing = standingStop();
    if (standing == nullptr) {
        try {
            beginStop();
        } catch (const std::exception& failure) {
            abandon(
                std::format("stop {} of {} could not begin: {}", mSequence.getAt() + 1, mStops.size(), failure.what())
            );
        }
        return;
    }
    const Stop& stop = *standing;

    // **A stop's own time begins on the frame after its world stood whole** (`MeasureWindow::getSinceWhole`): its
    // clock, its histories and its samples, so how many frames the world took to arrive moves nothing the stop
    // shows. Under the Repack the armed deck's world stood whole on its frame 182 in one run of a binary and 183
    // or 185 in others; counted from the stop's first frame, each run sampled its measured frames at another
    // place in the sequence and moved its water a frame further.
    //
    // The histories are reset on every frame of the wait and on the first after it, where the last reset lands:
    // the exposure adapts and the denoiser accumulates on every frame, and a run may not depend on frames that
    // only the world's arrival counted. Both this and the stager's reset, and neither is the other's spare: the
    // stager resets because a teleport is a discontinuity and its frames are drawn on a screen; this because the
    // wait's frames are not the stop's. A flight that goes on from the stop before keeps all three as they stand.
    const std::optional<std::uint32_t> sinceWhole = mMeasurer.getSinceWhole();
    if (sinceWhole.value_or(0) == 0 && mMeasurer.getStands() == WorldStands::Awaited) {
        Staging::forgetHistory();
    }

    // **The clock runs from there** (`Staging::stage` holds it from the move), and never where the stop is frozen:
    // a frozen stop is a reference, so a frame traced many times is the same frame and an accumulated picture
    // converges on the integral rather than on the animation. Set ahead of the world's update, it moves the next
    // frame's step: the engine has taken this one's.
    MWWorld::DateTimeManager& clock = *MWBase::Environment::get().getWorld()->getTimeManager();
    const bool runs = !stop.mSchedule.mFrozen && sinceWhole.has_value();
    if ((clock.getSimulationTimeScale() > 0.0f) != runs) {
        clock.setSimulationTimeScale(runs ? 1.0f : 0.0f);
    }
    if (sinceWhole.has_value() && mHold.has_value()) {
        Staging::releaseHold(*mHold);
        mHold.reset();
    }

    // Where somebody plays the run, and nowhere else: a key pressed in a measured window would move what the
    // measurement records nothing of. And not while a menu or the console has the keys: they all read the
    // keyboard's state and not the game's input, so text typed in the console turned the sky.
    // A tour's window marks where its watcher looks, and its keys move nothing else.
    if (watchesWindow()) {
        const bool asked = mHome.wantsPicture();
        mHome.listen();
        if (!asked && mHome.wantsPicture()) {
            mWatch->mark(mWorldWatch);
        }
    }
    if (mRequest.mPlayed && !MWBase::Environment::get().getWindowManager()->isGuiMode()) {
        mHome.listen();
        mMemoryKey.listen();
        if (const SkyPress press = mSkyKeys.listen(); press.mSteps != 0) {
            mCamera.turnSkyBy(stop, press.mSteps, press.mAtOnce, *mClock);
        }
        const float seconds = MWBase::Environment::get().getFrameDuration();
        if (const std::optional<std::string> said = mClock->turn(mClockKeys.listen(), seconds); said.has_value()) {
            MWBase::Environment::get().getWindowManager()->messageBox(*said);
        }
        if (const Place* const left = mNote.getLeft(); left != nullptr) {
            mWalkers.take(mNavigationKeys.listen(), *left);
        }
    }
    if (mRequest.mPlayed) {
        mWalkers.step();
    }
    mCamera.step(stop, mMeasurer.getMeasuredIndex(), worldStep(mRequest.mStep), *mClock);

    // **After the camera has stepped and on every frame, warm-up included.** `CameraDriver::aim`
    // says why once is not enough; the warm-up frames stand at the route's start.
    mCamera.aim(stop);
}

bool Session::holdsGameClock() const {
    // A track's clock is the world's on the measured frames (`CameraDriver::step`), and held ahead of them, so a
    // take begins at its hour however long the world took to stand.
    const Stop* stop = standingStop();
    return stop != nullptr && stop->mSchedule.getTrack() != nullptr && !mMeasurer.getMeasuredIndex().has_value();
}

void Session::afterUpdate() {
    if (standingStop() == nullptr) {
        return;
    }
    if (!mReading.has_value()) {
        mReading.emplace();
    }
    mReading->read();
}

void Session::frame(const MWRender::FrameContext& context, const MWRender::FrameReport& report) {
    mUpscaler = describeUpscaler(context.mBackend.getProfile());
    const Stop* standing = standingStop();
    if (standing == nullptr) {
        return;
    }
    const Stop& stop = *standing;
    assert(mReading.has_value() && "a frame drawn that no update came before");
    assert(!mLastFrame.has_value() && "a frame drawn between a stop's last and its end");

    // The frame just drawn, which is the one on the screen: the camera the player turned during the frame's own
    // update, the eye the route flew, the sky the turn crossed and the air the renderer stepped; taken before
    // the frame, the note would be a camera one update behind the picture. The last one taken is what
    // `RunRecord::conclude` publishes. Every frame only where somebody plays the run, which is where the title
    // shows the note and the Home key reads it: work here lands in the next frame's time, so a measured run
    // takes the note once, at each stop's end.
    if (mRequest.mPlayed) {
        mNote.take(*mReading, report.mAir);
        mHome.answer(mNote.getLeft(), report, context.mBackend.getExtents());
        mMemoryKey.answer(context);
    } else if (watchesWindow()) {
        mNote.take(*mReading, report.mAir);
        mHome.answer(mNote.getLeft(), report, context.mBackend.getExtents());
    }

    if (mSequence.probeSample().has_value()) {
        mLastFrame.emplace(LastFrame{ .mCloses = Closes::Probed, .mContext = context, .mReport = report });
        return;
    }

    // The watch after the measurer, which closes the span the frame before worked in: a hitch is read there.
    const Measurer::Verdict verdict = mMeasurer.frame(stop, context, report, *mReading, mCamera.hasArrived());
    mJudge.judge(
        report, mMeasurer.getMeasuredSpan().has_value() ? MWRender::Judges::Everything : MWRender::Judges::ContentAlone
    );
    if (const std::optional<ClosedSpan>& measured = mMeasurer.getMeasuredSpan();
        mTraces.has_value() && measured.has_value()) {
        mTraces->frame(stop.mPlace.mName, measured->mSpend.seen(), report.mArrived);
    }
    if (mWatch.has_value()) {
        mWatch->frame(mWorldWatch.frameOf(context, report, mMeasurer.getMeasuredSpan()), mWorldWatch);
        takeRaised(mWorldWatch);
    }

    switch (verdict) {
        case Measurer::Verdict::Going:
            return;
        case Measurer::Verdict::Failed:
            mLastFrame.emplace(LastFrame{ .mCloses = Closes::Failed, .mContext = context, .mReport = report });
            return;
        case Measurer::Verdict::Ended:
            mLastFrame.emplace(LastFrame{ .mCloses = Closes::Measured, .mContext = context, .mReport = report });
            return;
    }
}

void Session::afterFrame() {
    if (!mLastFrame.has_value()) {
        return;
    }
    const LastFrame last = *std::exchange(mLastFrame, std::nullopt);
    const Stop& stop = *standingStop();

    switch (last.mCloses) {
        case Closes::Measured:
            endStop(stop, last.mContext, last.mReport);
            return;
        case Closes::Failed:
            // The stop measured no place, so the measurer is left and not finished.
            mMeasurer.leave(last.mContext);
            failStop(stop, mMeasurer.getFailure());
            return;
        case Closes::Probed:
            mMeasurer.probe(stop, last.mContext.mBackend, last.mReport.mFrame);
            mSequence.probed();
            finishIfDone();
            return;
    }
}

void Session::endStop(const Stop& stop, const MWRender::FrameContext& context, const MWRender::FrameReport& report) {
    const Route* const route = stop.mSchedule.getRoute();

    if (!mRequest.mPlayed) {
        mNote.take(*mReading, report.mAir);
    }

    mRecord.add(mMeasurer.finish(
        stop, context, report, *mReading, route != nullptr ? mCamera.getTravelled(*route) : 1.0f, mWriter
    ));

    // What the process holds and what the stop spent, at every stop's end: a run cut short still says it, where
    // the report is printed at the run's end.
    const BenchPlace& ended = mRecord.getPlaces().back();
    Log(Debug::Info) << "After stop " << (mSequence.getAt() + 1) << ":\n"
                     << (ended.mHeld.mHost.has_value() ? describeHostMemory(*ended.mHeld.mHost) : std::string())
                     << describeCounted(
                            "  it spent", mRecord.spentAt(mRecord.getPlaces().size() - 1), ended.mHeld.mCaches
                        )
                     << describeThreads(ended.mThreads) << describeDisk(ended.mDisk)
                     << std::format(
                            "  the system's memory read in {:.2f} ms at the most, and the stop's end in {:.2f}",
                            Common::millisecondsOf(ended.mPeak.mSystemRead), ended.mSampleMs
                        );
    if (mTraces.has_value()) {
        mTraces->endStop();
    }
    Vitals::raiseUse(mBoard, ended.mThreads, ended.mDisk);
    if (mWatch.has_value()) {
        takeRaised(mWorldWatch);
        mWatch->endLeg(stop, mRecord.getPlaces().back(), mRecord.takeFailedChecks(), mWorldWatch);
        writeSoFar(stop);
    }

    if (!mMeasurer.getFailure().empty()) {
        failStop(stop, mMeasurer.getFailure());
        return;
    }

    // **A still stands one frame more, for its probe**, after its record is written, so the
    // probe is no frame of the stop's: nothing measures it and nothing writes its picture.
    mSequence.measured(mMeasurer.probeSample(stop));
    finishIfDone();
}

void Session::failStop(const Stop& stop, const std::string_view why) {
    if (mRequest.mWhenAStopFails == WhenAStopFails::EndsTheRun) {
        abandon(why);
        return;
    }

    // Said at the level of news and not of an error, which a run that hears the log would count a second time
    // beside the failure it records (`TourWatch::failLeg`).
    Log(Debug::Info) << "Ray tracing session: stop " << (mSequence.getAt() + 1) << " of " << mStops.size()
                     << " failed, and the run goes on: " << why;
    if (mWatch.has_value()) {
        mWatch->failLeg(stop, why, mWorldWatch);
        writeSoFar(stop);
    }
    mRecord.fail(stop, why);
    mSequence.failed();
    finishIfDone();
}

void Session::finishIfDone() {
    if (!mSequence.isDone()) {
        return;
    }

    // **What holds the private memory past the heap, once, at the session's end**, where the system walks it
    // (Windows): a driver's or a library's own allocations show as the other regions. Never at a stop's end: the
    // walk reads every block of the heap under its lock, 25 s of a Repack tour's last stop on the Windows
    // machine, and a stop that goes on from the one before measures from its first frame, which paid it. No
    // hang, as long as it takes: nothing is measured after it.
    {
        const Crash::HangPause walking;
        if (const std::optional<Platform::Process::PrivateMemoryHeld> held = Platform::Process::privateMemoryHeld();
            held.has_value()) {
            Log(Debug::Info) << std::format(
                "Host memory at the session's end: private memory {:.1f} MiB in the heaps' regions, {:.1f} MiB in "
                "{} other regions, the largest {:.1f} MiB, {} of them that large",
                Common::mebibytes(held->mHeaps), Common::mebibytes(held->mOther), held->mOtherRegions,
                Common::mebibytes(held->mLargestOther), held->mLargestOtherRegions
            );
        }
    }
    finish();
}

void Session::finish() {
    noteFindings();
    mRecord.finish(mRequest);

    // The way the quit key ends a session, and not `exit`: tearing the process down where it stood would leave
    // the save, the log and the device wherever they happened to be.
    if (quitsAtEnd(mRequest.mPurpose)) {
        MWBase::Environment::get().getStateManager()->requestQuit();
    }
}
} // namespace RtxTool
