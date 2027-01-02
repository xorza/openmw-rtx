#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <apps/openmw/engine.hpp>
#include <apps/openmw/mwrender/rtx/rtxrun.hpp>
#include <apps/openmw/mwrender/rtx/run/framejudge.hpp>
#include <apps/openmw/mwrender/rtx/run/framereport.hpp>
#include <apps/rtxtool/model/benchrun.hpp>
#include <apps/rtxtool/model/frametraces.hpp>
#include <apps/rtxtool/model/runphase.hpp>
#include <apps/rtxtool/model/runrecord.hpp>
#include <apps/rtxtool/model/tourwatch.hpp>
#include <apps/rtxtool/window/clockkeys.hpp>
#include <apps/rtxtool/window/homekey.hpp>
#include <apps/rtxtool/window/navigationkeys.hpp>
#include <apps/rtxtool/window/skykeys.hpp>
#include <components/rtx/frame/exposurerule.hpp>
#include <components/rtx/frame/reconstruction.hpp>
#include <components/rtx/world/frameworld.hpp>
#include <components/upscaling/upscaling.hpp>
#include <components/vitals/incident.hpp>

#include "cameradriver.hpp"
#include "gameclock.hpp"
#include "gamereading.hpp"
#include "measurer.hpp"
#include "memorykey.hpp"
#include "stager.hpp"
#include "standingnote.hpp"
#include "stopwriter.hpp"
#include "walkers.hpp"
#include "worldwatch.hpp"

namespace Disk {
class FileSystem;
}

namespace Vitals {
class Board;
}

namespace Threads {
class ThreadSystem;
}

namespace MWRender {
class Renderer;
struct RendererSpec;
} // namespace MWRender

namespace RtxTool {
/// Drives a run of the game and measures it: the game, because a staged world never pays for the whole-graph
/// walk, the sweep or a cell arriving, which are what cost a frame. It reads the world through
/// `MWBase::Environment`, is fed each frame by `MWRender::RtxRenderer` through the interface it implements, and
/// ends the run through `StateManager::requestQuit` the way the player's quit key does.
///
/// The sequence and nothing else: a stop is staged by `Staging`, flown by the `CameraDriver`, noted by the
/// `StandingNote` and measured by the `Measurer`; this is the engine's host that says which runs when. It is
/// built before the engine and makes the renderer with itself installed as `RtxSetup::mRun`; what it came to is
/// read with `describe` once `Engine::go` has returned, where a run that ends its last stop and a window
/// somebody closes both end, and only the first ever reaches `finish`.
class Session final : public MWRender::RtxRun, public OMW::EngineHost {
public:
    /// @param disk the harness's own, `gameDisk` what the game it measures reads through.
    Session(
        Threads::ThreadSystem& threads,
        Disk::FileSystem& disk,
        const Disk::FileSystem& gameDisk,
        Vitals::Board& board,
        SessionRequest request
    );

    /// Pinned: its measurer holds the request and the record beside it, and its installed run
    /// answers to it, by reference. The request is as it was asked from here on, which nothing rewrites.
    Session(const Session&) = delete;
    Session& operator=(const Session&) = delete;
    ~Session() override = default;

    /// The renderer this tool exists to drive, made with the run: the engine starts no renderer
    /// of its own and never sees the run.
    std::unique_ptr<MWRender::Renderer> createRenderer(const MWRender::RendererSpec& spec) override;

    /// The run's own step, or the wall for a window somebody watches.
    std::optional<float> getFrameStep() const override;

    std::optional<std::uint32_t> getSampleFrame() const override;
    std::uint32_t getAccumulated() const override;
    std::optional<Rtx::ReconstructionRequest> getReconstruction() const override;
    std::optional<Rtx::ExposureRule> getExposure() const override;
    std::optional<Upscaling::Upscale> getUpscale() const override;
    bool wantsSecondWalk() const override;
    bool wantsFrameCopy() const override;
    std::optional<Rtx::AirClock> getHeldAir() const override;

    /// Starts the stop that is due, or moves the running one a frame on. Does nothing until the
    /// game has a world to stand in.
    void beforeFrame() override;

    /// Closes the stop whose last frame was just drawn: it walks the game's tables, places what a picture is of and may
    /// ask the game to quit, which no script may do beside it.
    void afterFrame() override;

    /// Through the frames of a take ahead of its measured ones: on those the world runs the clock, at the pace
    /// the track's hours ask (`CameraDriver::step`) or the stop names (`Schedule::mClockTimes`).
    bool holdsGameClock() const override;

    /// None, in every verb: a run nobody plays has nobody to answer, and a box would stop the world as it stops
    /// a film's (a film flown past Seyda Neen's census office stood paused behind `CharGenJournalMessage`).
    bool showsScriptMessageBoxes() const override { return false; }

    std::optional<std::filesystem::path> getSavesFolder() const override;

    std::optional<std::filesystem::path> getStoresFolder(const std::filesystem::path& cache) const override;

    /// Reads what the frame about to be drawn records of the game (`GameReading`).
    void afterUpdate() override;

    /// Measures the frame, and keeps it where it is its stop's last.
    void frame(const MWRender::FrameContext& context, const MWRender::FrameReport& report) override;

    /// The note, and for a tour the leg and the findings so far before it.
    std::string_view describeTitle() override;

    /// After `Engine::go` returns: a run meant to end on its own that ended before its last stop, a window
    /// closed or a script's quit, is abandoned there, so it fails, writes what it reached, and is compared,
    /// where it would otherwise exit nought and leave the last run's record standing.
    void endedEarly();

    const SessionRequest& getRequest() const { return mRequest; }

    /// What the run came to: the places, the report, the verdict, where the eye was left and the pictures it
    /// kept. Asked once, as the pictures are handed over.
    SessionResult conclude();

private:
    /// Ends the run as a failure, saying why, and asks the game to quit. An exit status and not
    /// a throw, because a run that cannot go on has still measured whatever it reached.
    void abandon(std::string_view why);

    /// Whether a tour is watched in a window: its Home marks, and its note is taken every frame for it.
    bool watchesWindow() const;

    /// The record and the findings so far, written after every leg, so a tour that dies says how far it came.
    void writeSoFar(const Stop& stop);

    /// Puts the findings in the record, and fails it where they fail the run: before the record is written.
    void noteFindings();

    /// A stop that cannot go on: the run ends there, or the stop is recorded as failed and the next begins
    /// (`SessionRequest::mWhenAStopFails`).
    void failStop(const Stop& stop, std::string_view why);

    /// **The one door a run's stops come through**, once: as the renderer is made for a run that states them,
    /// and where the world first stands for a tour, which plans them there. Refused or settled under what the
    /// renderer came to (`settleStops`), then what depends on their number and lengths: both reserves and the
    /// sequence's count. Why they cannot be traced, or nothing.
    [[nodiscard]] std::optional<std::string> adoptStops(std::vector<Stop> stops);

    /// Whether the world stands already for `stop`, the next to begin: where its plan goes on from the stop before
    /// (`Schedule::mContinues`, which nothing else reads) and that one was measured. One that failed left its
    /// world wherever it had come to, and one passed over was never staged, so the stop is a cut.
    WorldStands standsAt(const Stop& stop) const;

    /// Stages the next stop and starts its camera, its note and its count.
    void beginStop();

    /// Closes the stop, records it, and moves to the next one — or ends the run. `report` is
    /// the last measured frame's, which is the frame every writer describes.
    void endStop(const Stop& stop, const MWRender::FrameContext& context, const MWRender::FrameReport& report);

    /// After a step out of a stop: once the last has ended, the run is finished.
    void finishIfDone();

    /// Writes what the run was asked to write and asks the game to quit, where it ends by itself: after the last
    /// stop, and for a run whose sequence held none.
    void finish();

    /// The stop that stands, running or held for its probe, or null between stops and once the run is over.
    const Stop* standingStop() const;

    const SessionRequest mRequest;

    Vitals::Board& mBoard;
    MWRender::FrameJudge mJudge;

    /// What the renderer is made with: the request's (`SessionRequest::rendererSetup`), and
    /// this as the run. After the request, which it is made from.
    const MWRender::RtxSetup mInstalled;

    /// The world's clock, from the first stop on: a run is built before there is a world to have one.
    std::optional<GameClock> mClock;

    /// What the current stop's staging holds its world under until it stands whole, or nothing once let go of,
    /// and for a flight that goes on from the stop before, which is never staged.
    std::optional<Staging::Hold> mHold;

    /// The harness's own, and the game's.
    Disk::FileSystem& mDisk;
    const Disk::FileSystem& mGameDisk;

    /// Where the run is traced (`SessionRequest::mTraces`).
    std::optional<FrameTraces> mTraces;

    /// What a tour meets, where the request watches for findings (`SessionRequest::mWatching`).
    std::optional<TourWatch> mWatch;

    /// Hands the watch what was raised on the board since the last ask.
    void takeRaised(FindingPlaces& places);

    std::vector<Vitals::Incident> mRaised;
    NoPlaces mNoPlaces;

    /// The title, where more than the note is in it: a tour's leg, or what the navigator shows. Written once a second
    /// into the room it has.
    std::string mTitle;

    /// What the last frame of a stop came to.
    enum class Closes {
        /// The stop measured its place.
        Measured,

        /// The stop failed on a frame, its place not measured.
        Failed,

        /// The frame was the probe a still stands after its measured ones.
        Probed,
    };

    /// The last frame of the stop running, once it is drawn: what `afterFrame` closes the stop on. Good until the next
    /// frame is drawn, as what it was copied from.
    struct LastFrame {
        Closes mCloses;
        MWRender::FrameContext mContext;
        MWRender::FrameReport mReport;
    };

    std::optional<LastFrame> mLastFrame;

    /// What the renderer came to, once it is made: what the run's stops are settled under (`adoptStops`).
    std::optional<TracedUnder> mTraced;

    /// The stops the run flies, settled: empty until `adoptStops`, the one writer of them.
    std::vector<Stop> mStops;

    /// Where the run stands among them.
    RunSequence mSequence;

    /// What the run has come to so far: the places, the report and the verdict. Its own type,
    /// because everything with something to say writes into all of it. Before the measurer,
    /// which writes into it.
    RunRecord mRecord;

    CameraDriver mCamera;
    StandingNote mNote;

    /// What the stop's last frame read of the game, empty until its first.
    std::optional<GameReading> mReading;

    /// What reads the game for the watch. After the note and the reading it takes a finding's place by.
    WorldWatch mWorldWatch{ mNote, mReading };

    /// The upscaler the last frame passed through, as the title names it (`describeUpscaler`):
    /// read every frame, since a stop may trace at a mode of its own.
    std::string_view mUpscaler;
    HomeKey mHome;
    SkyKeys mSkyKeys;
    ClockKeys mClockKeys;
    MemoryKey mMemoryKey;
    NavigationKeys mNavigationKeys;
    Walkers mWalkers;
    Measurer mMeasurer;
    StopWriter mWriter;
};
} // namespace RtxTool
