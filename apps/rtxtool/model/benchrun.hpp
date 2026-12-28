#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <osg/Vec2i>
#include <osg/Vec3f>

#include <apps/openmw/mwrender/rtx/run/runsetup.hpp>
#include <components/misc/result.hpp>
#include <components/misc/worldposition.hpp>
#include <components/rtx/frame/exposurerule.hpp>
#include <components/rtx/frame/reconstruction.hpp>
#include <components/rtx/frame/renderprofile.hpp>
#include <components/rtx/options/frameextents.hpp>
#include <components/rtx/options/upscale.hpp>
#include <components/rtx/renderer/framereport.hpp>
#include <components/rtx/renderer/renderer.hpp>
#include <components/rtx/shaders/look.h>
#include <components/rtx/world/frameworld.hpp>
#include <components/rtx/world/weather.hpp>

#include "benchspec.hpp"
#include "cameratrack.hpp"
#include "exitstatus.hpp"
#include "expectations.hpp"
#include "findingkind.hpp"
#include "frameuse.hpp"
#include "pictureshelf.hpp"
#include "place.hpp"
#include "placefigures.hpp"
#include "runidentity.hpp"
#include "runpurpose.hpp"

namespace RtxTool
{
    /// How fast a measured run steps the world unless it states otherwise, in frames a second: world time and not
    /// wall time, so ten seconds is the same six hundred frames however fast the build draws them. Sixty because the
    /// frame budget is written against it. Never read in place of the step a run stated (`SessionRequest::mStep`).
    inline constexpr float sStepRate = 60.0f;

    /// How long one of those frames stands for, which is what a measured frame tells the renderer.
    inline constexpr float sStepSeconds = 1.0f / sStepRate;

    /// What one frame of world counts for where a run turns seconds into frames — a span, a flight,
    /// a turning sky: the stated step, or where the wall decides, the step a measured run states by
    /// default.
    inline float worldStep(const std::optional<float>& step)
    {
        return step.value_or(sStepSeconds);
    }

    /// One thing a run asserts about what the renderer was handed or what it drew, of the running
    /// game and never of a staged world, which reads its cells and dresses its people by rules of
    /// its own.
    enum class Check
    {
        /// A second walk over the same graph adds no mesh and no material, and stands no placement
        /// again: the property the incremental mirror rests on, and the only way to ask it is to
        /// ask twice.
        WalkTwice,

        /// Every placement wears a material something described. A placement wearing nothing is a
        /// surface the extractor could not read, which reaches the screen as grey.
        SurfacesDescribed,

        /// A room holds lights to cast. Asked of an interior and answered yes by every exterior,
        /// because a hillside at noon places none; a room that placed none looks dark rather than
        /// faulty.
        LightsPlaced,

        /// A route crossed cell boundaries, and not every crossing had to rebuild. An append and a
        /// rebuild are an order of magnitude apart.
        CrossingsAppend,

        /// An exterior's ground reaches past the square the simulation holds. `Rtx::CellStreamer`
        /// stands it off the land records, and a world stopping at the active grid looks like a
        /// short view rather than a fault.
        GroundReaches,

        /// Every cell of the reach stands its ground, one placement a cell: a cell the ring did not stand is a hole.
        /// The cells the game stands, under the player's feet, are held to every one; the rest of the reach is short
        /// by no more than the ring's one cell a frame leaves a stop that flies (`Rtx::AdoptionBacklog`), which is
        /// nought wherever the stop stands or flies no faster than the rule keeps up with.
        GroundStands,

        /// No two lights stand at the same point. The lamps of unloaded cells are read out of the
        /// content files, and a cell that then loads brings its own copy of each.
        LightsNotDoubled,

        /// No static stands twice: nothing the cell ring stands off the content files is a reference the game has
        /// stood in its graph. The ring drops a cell's statics the frame the cell enters the active grid; one it
        /// kept would stand beside the game's, a building where the game put none.
        StaticsNotDoubled,

        /// Every gate that decided agrees with the game in the cells it has loaded: a reference behind an open gate
        /// is up and one behind a closed gate is down, as the reference's own script left it. A disagreement is a
        /// stage seen from afar that the cell changes as it loads.
        GatesAgree,

        /// Every texture the scene named could be read; an unreadable one is drawn grey.
        TexturesReadable,

        /// Nothing the world's mirror fills grew past the room it was made with, at any frame of the
        /// run (`MWRender::WorldMirror::countPastRoom`): a growth moves every entry on the frame a
        /// cell arrives, which the rooms exist to keep off the frame path.
        RoomsHeld,

        /// The frame was drawn from the camera the stop asked for, because a camera something else
        /// moved gives figures that look reasonable. Answered yes by a stop that named no camera,
        /// by a free-camera stop, and by a routed one.
        CameraStands,

        /// The world stood under the weather the stop named, crossing into none, at its last measured frame. Asked
        /// of a stop that names a weather and turns none: a world left to settle can drop the ask and draw a clear
        /// sky under `balmora-storm-night`, saying so nowhere but in the report's `in Clear`.
        SkyNamed,

        /// `Rtx::sFramesInFlight` frames were in flight at every submit. The ring is sized for them and the game
        /// keeps them, so a submit that found fewer is a wait somebody put back. Asked of a place that stands still,
        /// because an arrival drains the ring by design.
        FramesOverlap,

        /// The queue was held as far behind the host as the run asked, by the hold's own zone over the measured
        /// frames. Asked of a run that asked for a hold: it is a premise of what such a run measures, and one that
        /// came out short is a run of something else.
        QueueHeld,

        /// No shader stored a NaN or an infinity, summed over the measured frames by the module that wrote it
        /// (`Rtx::NotFinite`). A history keeps one and spreads it, so the picture goes black in blocks.
        Finite,
    };

    /// What a check is called on a command line and in a report.
    std::string_view checkName(Check check);

    /// Every check there is, in the order they are run.
    std::span<const Check> everyCheck();

    struct Stop;

    /// Whether a place staged as `stop` can answer `check` at all, which is a different question
    /// from whether it passes. Beside the name in one table, so a new check says both.
    bool canAsk(Check check, const Stop& stop, const Rtx::RenderProfile& profile);

    /// **A length in samples a shown pixel**: as many frames, summed, as a frame of the run's own mode holds
    /// samples a shown pixel after `mAfter` frames of history, rounded down, at most `mMost` and never under one.
    /// The extents are the renderer's to give (DLSS's are NGX's), so a stop states its length this way and the
    /// session settles it into frames (`settleStops`).
    struct HeldFrames
    {
        std::uint32_t mAfter = 0;
        std::uint32_t mMost = 0;

        /// The frames this comes to where the run's frames are traced and shown at `traced`.
        std::uint32_t under(const Rtx::FrameExtents& traced) const;

        bool operator==(const HeldFrames&) const = default;
    };

    /// The eye stays where the stop's stand puts it.
    struct Stands
    {
    };

    /// **What moves the eye while a stop runs, one of three and never two**: nothing; a route flown to its end; or
    /// the flight a film's take or a tour's leg makes through its keys, frame by frame over the measured frames,
    /// with the hour and the sky it runs under, the warm-up standing at its first frame. No reader decides whether
    /// a route or a track wins, since a stop cannot hold both.
    using Motion = std::variant<Stands, Route, CameraTrack>;

    /// How long a stop runs and what moves while it does.
    struct Schedule
    {
        /// How long it runs and how much of it is thrown away first.
        BenchSpec mSpec{};

        /// What moves the eye while it runs.
        Motion mMotion{};

        constexpr const Route* getRoute() const { return std::get_if<Route>(&mMotion); }
        constexpr const CameraTrack* getTrack() const { return std::get_if<CameraTrack>(&mMotion); }

        /// How many differently-seeded frames to average into one picture, or nought for none. A
        /// converged reference is the only ground truth a sampled renderer has: error falls as the
        /// square root of this, a hundred is a clean picture and a thousand is a reference.
        std::uint32_t mAccumulate = 0;

        /// How many frames the stop measures and sums where that is the samples a frame of the run's mode holds,
        /// which no reader of the stop sees: `settleStops` fills `mSpec.mRun` and `mAccumulate`
        /// from it and clears it before the first frame.
        std::optional<HeldFrames> mHeld{};

        /// Where the stop's frames start in the sampler's sequence, added to the count the renderer samples by
        /// (`MWRender::RtxRun::getSampleFrame`). Two stops at one place, the world held, draw the same samples frame
        /// for frame unless this sets them apart, and a mean of independent draws is then one draw again.
        std::uint32_t mSampleOffset = 0;

        /// What every frame of the stop asks of the reconstruction and of the exposure in place of
        /// the profile's, or nothing for the profile's: `MWRender::RtxRun::getReconstruction`.
        std::optional<Rtx::ReconstructionRequest> mReconstruction{};
        std::optional<Rtx::ExposureRule> mExposure{};

        /// What the stop upscales by in place of the run's mode, or nothing for the run's:
        /// `MWRender::RtxRun::getUpscale`.
        std::optional<Rtx::Upscale> mUpscale{};

        /// Weathers to turn the sky through while the stop runs, in order and round again, as
        /// transitions: what the renderer has to survive is an emitter freed on an ordinary frame.
        /// Asking for it stops the run being a benchmark.
        std::vector<Rtx::Weather> mTurnThrough{};

        /// The game clock's speed over the stop's measured frames as a multiple of the game's own, run by the world
        /// itself through its `timescale` as a player's game runs it, and held over the frames ahead of them; or
        /// nothing for the clock the stop's track or the world keeps. A tour's.
        std::optional<float> mClockTimes{};

        /// Whether the world's clock is held still while the stop runs, so a still frame traced
        /// many times is the same frame. `DateTimeManager::setSimulationTimeScale` is where it
        /// lands, so nothing in the world moves.
        bool mFrozen = false;

        /// Whether the player keeps their own camera: a session somebody flies, `VerbPolicy::mPlayed`. A view's
        /// coordinates are where a camera stands and not where a body fits, so collision comes off with it.
        bool mFreeCamera = false;

        /// Whether the stop's flight goes on from the stop before's last frame, so it restages nothing: no cell, no
        /// eye and no sky set, and no warm-up, as the world, the histories and the camera stand where the last stop
        /// left them. A tour's turn between two rows (`TourLeg::mContinues`). The plan's word, which holds only where
        /// the stop before was measured (`Session::standsAt`).
        bool mContinues = false;
    };

    /// What a stop writes, and when.
    struct Actions
    {
        /// Where the last measured frame is written as a PNG, and at what depth.
        struct Capture
        {
            std::filesystem::path mFile;

            /// The frame's bytes as shown, or the sum's own picture at sixteen bits a channel
            /// (`Rtx::Renderer::readDeepPixels`), undithered: a reference's, which a bias is measured
            /// against and whose byte would stand under it. Only a stop that sums
            /// (`Schedule::mAccumulate`) takes a deep one.
            enum class Depth
            {
                Shown,
                Deep,
            };
            Depth mDepth = Depth::Shown;
        };
        std::optional<Capture> mCapture;

        /// A mean the last measured frame is added to, which the stop that adds the `mOf`th writes
        /// to `mFile` as a PNG: what a picture converges to, which no one stop draws. The stops one
        /// mean takes run one after another.
        struct Mean
        {
            std::filesystem::path mFile;
            std::uint32_t mOf = 0;
        };
        std::optional<Mean> mMean;

        /// Where every measured frame's figures are written, a frame a line, or empty for none:
        /// `writeFrameTimes` says what for.
        std::filesystem::path mFrameTimes;

        /// Whether the scene the renderer was handed is reported: what it holds, what it could not
        /// place, and one number for the whole of it.
        bool mDigest = false;

        /// Whether the scene report says what a second walk of the same graph added. The largest
        /// cost a frame has, so only a stop that asked pays for it: this, or `Check::WalkTwice`.
        bool mWalkTwice = false;

        /// Where one local-map tile of the place is written, framed the way the game's own compass
        /// frames one.
        std::filesystem::path mMapTile;

        /// Whose inventory doll to write, and where: a picture of a subject and not of the world,
        /// assembled by `MWRender::NpcAnimation` and traced against a scene of its own.
        struct Doll
        {
            std::string mWho;
            std::filesystem::path mFile;
        };
        std::optional<Doll> mDoll;

        /// A word to look for among the textures the scene around this place is wearing — what a
        /// frame would trace, rather than what the content files say stands near.
        std::string mFind;

        /// Where every measured frame is written as a numbered PNG, a film's frames: the directory,
        /// and the number the stop's first measured frame takes, so a take's frames follow the take
        /// before's whatever order they come back in.
        struct Film
        {
            std::filesystem::path mDirectory;
            std::uint32_t mFirst = 0;
        };
        std::optional<Film> mFilm;

        /// Whether every measured frame is read back and hashed, which serialises every frame
        /// against the device and so stops the run being a benchmark.
        bool mHash = false;

        /// What this stop asserts. Empty for a stop that only draws.
        std::vector<Check> mChecks;

        /// The exterior cells the stop must cover: each is covered once a frame lacked nothing of the world while
        /// the player was in its column, and one the flight outran is a finding (`FindingKind::Outrun`). A tour's
        /// land leg's.
        std::vector<osg::Vec2i> mCovers;

        /// Where the stop stands in a soak: the first pass, or the same flight flown again at the run's end, whose
        /// figures are held against the first's (`FindingKind::Growth`). A tour's first land leg and its closing leg.
        enum class Soak : std::uint8_t
        {
            None,
            First,
            Again,
        };
        Soak mSoak = Soak::None;

        /// Whether the graph is walked a second time: for the report, or for the check that asks
        /// what the walk added.
        bool walksTwice() const;
    };

    /// What a stop whose place the content does not hold comes to (`Staging::stage`): it is passed over either way and
    /// the run goes on, as a test runner goes on past a test whose premise is missing.
    enum class WhenAbsent : std::uint8_t
    {
        /// The run fails at its end: somebody named the stop, so its absence is the content's fault or theirs.
        Fails,

        /// The run does not fail: the stop came of `--views=all`, which is every view the content can show.
        Skips,
    };

    /// One place a run visits, and everything that is true of it.
    struct Stop
    {
        Place mPlace{};
        Schedule mSchedule{};
        Actions mActions{};
        WhenAbsent mWhenAbsent = WhenAbsent::Fails;
    };

    /// What a run does with a stop that fails as it runs: the world that never stood whole, a pause nobody closed.
    enum class WhenAStopFails : std::uint8_t
    {
        /// The run ends there, failed: what it measured after would rest on a stop that broke.
        EndsTheRun,

        /// The stop is recorded as failed, the run fails at its end, and the next stop begins: a tour's leg, whose
        /// next is a place of its own.
        GoesOn,
    };

    /// A whole run, as one description, filled by a launcher and read by the renderer.
    struct SessionRequest
    {
        /// The stops as they were asked. What a run flies is the session's own, refused or settled from these
        /// once its renderer is made (`settleStops`), so nothing reads a length off these.
        std::vector<Stop> mStops;

        /// What the renderer is made with: the command's (`Framed::mSetup`), hidden and stepped unless it says
        /// otherwise.
        MWRender::RunSetup mSetup;

        /// How long every frame stands for, in seconds, or nothing to time each one off the wall: what the run hands
        /// the engine's frame clock (`OMW::EngineHost::getFrameStep`), the one source the renderer reads it from.
        /// Everything the world animates steps by it, so two runs of one build are the same run. A window somebody
        /// watches wants the wall. A run's and never a setting's: a file that could state a step once would turn a
        /// played game into a fixed-step run for good.
        std::optional<float> mStep;

        /// What the command draws its frames for (`VerbPolicy::mUse`), which the report's header says.
        FrameUse mUse = FrameUse::Looked;

        /// What the run is of, for the record's own header, but for the card, which the first stop adds.
        RunIdentity mIdentity;

        /// Whether somebody plays the session (`VerbPolicy::mPlayed`): the menus are theirs to open
        /// and close, and a model's companion maps are named by the player's patterns. Otherwise the
        /// run closes any a script opens, draws the interface only where `mHud` asks, and takes the
        /// shipped patterns, so two machines with the same content trace one scene; what a `_spec`
        /// map's channels mean is measured on each map (`Rtx::ImageFacts::mSpecularLayout`).
        bool mPlayed = false;

        /// Whether the game's HUD is drawn over the picture, and for a session nobody plays whether
        /// anything of the interface is. Off by default: a picture is of the world, and the bars and
        /// the compass are the played game's.
        bool mHud = false;

        /// Whether the player's selected spell stands ready, and its effects on the hands, at a stop
        /// that names no weapon, in place of the hands put away.
        bool mSpellHands = false;

        /// Whether the played game's vanity camera may take over, the orbit round the player after `fVanityDelay`
        /// seconds with nobody at the keys. Off by default: a window somebody is reading must not start turning.
        bool mVanity = false;

        /// The magnitude of Night-Eye the player wears at every stop, as a constant effect would put
        /// it on them: what the game turns into `0.7 × magnitude / 100` over the ambient. Nought, the
        /// effect off, by default.
        std::int32_t mNightEye = 0;

        /// What the world's random draws are seeded with at every stop's first frame, so a stop's world is a
        /// function of the seed and the frames. The engine is seeded once at start, and what the start consumes
        /// before a stop begins is not a count of frames: it moved with the cache and the environment, and every
        /// wandering body then stood elsewhere from the first measured frame.
        std::uint32_t mRandomSeed = 0;

        /// Whether the run flies its stops, with the files it then writes and whether it ends by itself, or only
        /// says what it would fly.
        RunPurpose mPurpose = Flies{};

        /// The hashes the run's own are compared with, or empty for none.
        std::filesystem::path mAgainst;

        /// Where every hashed frame's picture is written as well, or empty to keep only the hash:
        /// what a pair that differed is diffed pixel by pixel from, since a hash says which frame
        /// and never where in it.
        std::filesystem::path mPictures;

        /// Whether every picture a stop writes is kept as well, for the verb that judges them once the run is
        /// over (`SessionResult::mShelf`).
        bool mKeepsPictures = false;

        /// Where a window appends a film's key on every Home press, or empty for none.
        std::filesystem::path mKeys;

        /// Where a window writes the picture of every Home press, the press's block inside it.
        std::filesystem::path mHomePictures;

        /// Where a run that stops on a store not finite (`stopAt`) writes what the renderer kept of the frame
        /// that stored one (`Rtx::Renderer::takeNotFiniteFrame`): the verb's folder.
        std::filesystem::path mKeptFrames;

        /// perf's control fifo, or empty where the run is not being profiled.
        std::filesystem::path mPerfControl;

        /// Where the game's saves go (`ownSavesFolder`), or empty for the player's own.
        std::filesystem::path mSaves;

        /// Makes the run's stops where the world first stands, handed the world's own `timescale`, in place of
        /// `mStops`: a tour's, whose route is the content that loaded (`planTour`). Asked once, before any stop
        /// begins; none answered ends the run, passed. Its stops take no upscaling mode of their own, since the
        /// renderer is made before they are known (`rendererSetup`).
        std::function<std::vector<Stop>(float ownTimeScale)> mPlanWhereTheWorldStands;

        WhenAStopFails mWhenAStopFails = WhenAStopFails::EndsTheRun;

        /// What a run that turns what it meets into findings fails on besides the faults (`FindingKind`), whether its
        /// frames are held to the step, which makes a slow frame the limiter's and no finding, and where the findings
        /// are written after every stop, so a run that dies says how far it came: a tour's.
        struct Watching
        {
            std::vector<FindingKind> mFailOn;
            bool mPaced = false;
            std::filesystem::path mFindings;

            /// What the content is known to meet (`--expected`), which fails no run.
            Expectations mExpected{};
        };

        /// Whether the run watches for findings (`TourWatch`), or nothing.
        std::optional<Watching> mWatching;

        /// Which suite the stops came from, for the record's own header.
        std::string mSuite;

        /// Why the run stops at the frame `finished` answers for, or nothing where it goes on.
        /// **Where somebody plays the run, at the first frame that stored a value that was not finite**: a window
        /// that flies until it is closed measures nothing, so nothing after would say so, and what a NaN reaches it
        /// spreads to. Elsewhere the stop's end says it, where `Check::Finite` is asked.
        std::optional<std::string> stopAt(const Rtx::FrameResult& finished) const;

        /// What the renderer is made with: `mSetup`, with the run's upscaling mode and every one a
        /// stop takes as the modes it keeps room for (`RunProfile::mReservedUpscales`), each once
        /// and in order. A stop traced at another mode than the stop before then stands the world
        /// that stop stood, which a picture held against another stop's must.
        MWRender::RunSetup rendererSetup() const;
    };

    /// What the renderer a run is traced by came to, once it is made: what the run's stops are settled under.
    struct TracedUnder
    {
        /// What it traces and shows the run's own mode at.
        Rtx::FrameExtents mExtents;

        /// What its upscaler takes, which says whether it filters the light itself. The stricter of the two unless
        /// said, so one left unsaid refuses a stop and never passes one.
        Rtx::UpscalerInput mInput = Rtx::UpscalerInput::Noisy;
    };

    /// Why no frame can be traced at `profile` alone under an upscaler that takes `input`, or nothing where one
    /// can: the light asked unfiltered at a mode that upscales, where the upscaler filters the light itself
    /// (`Rtx::rendererFilters`). The profile is what a frame is traced at wherever no stop says otherwise: ahead of
    /// the first stop, on the frame a stop is passed over or a run is abandoned, and through every leg of a tour,
    /// whose stops are not known until its world stands. So it is asked as the renderer is made, of every run.
    std::optional<std::string> refusalOf(const Rtx::RenderProfile& profile, Rtx::UpscalerInput input);

    /// **The stops a run flies, from the stops it was asked**, and the one way to them: refused, saying why, where
    /// a stop asks for the light unfiltered at a mode that upscales and the upscaler filters the light itself there
    /// (`Rtx::rendererFilters`), which would break the reconstruction's contract on that stop's first frame; else
    /// each stop whose length is samples a shown pixel (`Schedule::mHeld`) settled into frames at the extents the
    /// renderer made. One call and not two, so stops that arrive late, a tour's, are refused as stated ones are.
    Result<std::vector<Stop>, std::string> settleStops(
        std::vector<Stop> stops, const Rtx::RenderProfile& profile, const TracedUnder& under);

    /// The hour and the weather a place stands under where neither the view nor the command line
    /// names one: what a picture of a place is taken at. Not the hour a budget is written against
    /// — a low sun doubles the trace — which is why the views the target is judged on fix `hour`.
    inline constexpr float sDefaultHour = 12.0f;
    inline constexpr Rtx::Weather sDefaultWeather = Rtx::Weather::Clear;

    /// How many frames a picture warms up over once the world stands whole, so it shows what a player standing
    /// there sees and every draw of it is a frame of its own: every command but `bench`, and a film's take after
    /// its cut. Four times the longest history's length `N` (`ACCUMULATE_FRAMES`, the glossy and the pane filters'; the
    /// accumulator's is shorter at any rate a frame runs at, `ACCUMULATE_SECONDS`): its weight on the frame the cut
    /// left is `(1 - 1/N)^4N`, under `e^-4` whatever `N` is (1.7% at 32), and the air's `0.9^4N` is 1.4 in a million
    /// at 32. Derived rather than stated, so a longer history lengthens it.
    inline const std::uint32_t sHistoryFrames = 4 * static_cast<std::uint32_t>(Rtx::Shaders::ACCUMULATE_FRAMES);

    /// Runs `stop` for `frames` once the world stood whole and its histories converged over
    /// `sHistoryFrames`, so its pictures are the ones a player standing there sees. Still where
    /// the command's row freezes the world (`VerbPolicy::mFreezes`), which `sessionFor` applies.
    ///
    /// @param frames how many to measure once the world has arrived. Why a command wants more
    ///        than one is that command's to say.
    void measureFrames(Stop& stop, std::uint32_t frames = 1);

    /// What a launcher reads back once `Engine::go` has returned.
    struct SessionResult
    {
        /// Failed where a stop somebody named could not be reached (`WhenAbsent::Fails`) or something else failed
        /// the run; else differed where a hashed frame differed from its reference; else passed.
        ExitStatus mExitStatus = ExitStatus::Passed;

        std::vector<BenchPlace> mPlaces;

        /// What the run printed, whole, for a launcher whose output is read rather than logged.
        std::string mReport;

        /// Where the run was left, as a stop that would put a camera back there, so a place somebody
        /// flew to and closed the window on is not lost. Nothing where no stop began.
        std::optional<Place> mLeft;

        /// The stops passed over, by name and in the order met (`RunRecord::skip`), a name once a stop that bore it:
        /// each wrote nothing, so a verb that planned what its stops write judges the others' alone.
        std::vector<std::string> mPassedOver;

        /// Every picture the stops wrote, where the request kept them (`SessionRequest::mKeepsPictures`): the
        /// result's and not the verb's, so nothing the verb holds is written into while the run lasts.
        PictureShelf mShelf;

        /// The extents the run's frames were traced and shown at, once the renderer made them, for the verb whose
        /// figures follow from them, as `noise`'s bar does. Nothing where no renderer was made.
        std::optional<Rtx::FrameExtents> mTraced;
    };

}
