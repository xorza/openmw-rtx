#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <apps/openmw/mwrender/rtx/run/rtxbackend.hpp>
#include <apps/rtxtool/model/benchrun.hpp>
#include <apps/rtxtool/model/film.hpp>
#include <apps/rtxtool/model/viewfile.hpp>
#include <apps/rtxtool/model/walk.hpp>
#include <apps/rtxtool/pictures/compare.hpp>
#include <apps/rtxtool/pictures/noise.hpp>
#include <components/rtx/base/shaderset.hpp>

#include "framed.hpp"
#include "toolline.hpp"
#include "verbs.hpp"

namespace Disk {
class FileSystem;
}

namespace Threads {
class ThreadSystem;
}

namespace Vitals {
class Board;
}

namespace Files {
struct ConfigurationManager;
}

namespace RtxTool {
/// What every command is handed: the line it was given, read once (`ToolOptions::read`), the
/// configuration that line was read against, and which of the resources' shader sets a renderer
/// reads — the one the driver's cache was pointed at.
struct Command {
    Threads::ThreadSystem& mThreads;

    /// What the harness reads and writes its own files through.
    Disk::FileSystem& mDisk;

    /// The game's, whose figures are the game's alone.
    Disk::FileSystem& mGameDisk;
    Vitals::Board& mBoard;
    const ToolLine& mLine;
    Files::ConfigurationManager& mConfig;

    /// The run's own directory (`ownConfigDirectory`), which its saves go inside.
    const std::filesystem::path& mOwnDirectory;

    const Rtx::ShaderSet& mShaders;

    /// The set's name (`HarnessShaders::getName`).
    std::string_view mShadersName;
    Verb mVerb;

    /// What draws the run's frames (`backendFor`).
    MWRender::RtxBackend mBackend;
    const ShippedDefaults& mShipped;
};

/// The backend `verb` runs on where the environment asks for `asked` (`MWRender::askedBackend`). Throws `LineRefused`
/// where the command needs a picture and that one draws none.
MWRender::RtxBackend backendFor(Verb verb, MWRender::RtxBackend asked);

/// A run as a verb hands it to the game: the window it is presented in, and everything else the session reads.
struct HostedRun {
    WindowRequest mWindow;
    SessionRequest mRequest;

    /// How the game streams cells in, where the run flies faster than a player and asks for a player's
    /// streaming (`preloadFlownAt`); nothing for the shipped file's.
    std::optional<CellPreload> mPreload{};

    /// The physics worker threads, where the run takes the game's own threaded physics; nothing for the frame's
    /// own thread, so a run is the same run twice (`applyHostedSettings`).
    std::optional<std::int32_t> mPhysicsThreads{};

    /// What the line asks of the settings and the process, as the command was framed with (`Framed::mAsks`).
    HostAsks mAsks{};

    /// **Every folder the run writes into, made where the run is hosted and not where it is planned**, so a
    /// plan is a function of its line that leaves nothing behind. A folder made on a key (`HomeKey`) or at the
    /// first kept frame is its writer's.
    std::vector<std::filesystem::path> mFolders{};
};

/// Where a verb writes its pictures: `--out`, or a directory named for the verb.
std::filesystem::path outOf(const Command& command);

/// Every view a run names, settled: a condition named on the command line is every place's, and none of them
/// keeps its own.
std::vector<Stop> stopsFrom(const std::vector<View>& views, const ToolLine& line, const Framed& framed);

/// The places a run of a suite visits, in the order it visits them.
struct SuiteRun {
    std::vector<View> mViews;

    /// Which suite, for the record's own header; empty where `--views` named the places.
    std::string mSuite;
};

/// `--views` beats `--suite`, and both name entries in `views.cfg`. Neither carries coordinates: those live
/// with the view, so the frame a picture is taken of and the frame a number is measured on stay one frame.
/// **What the suite says of the world goes onto `framed` here**, for every verb that runs one: whether it waits
/// for the ground (`BenchSuite::mSettled`), and its reach (`BenchSuite::mReach`) where the line names no
/// `--distant-cells`, which framing took already.
///
/// @param ownSuite the suite the verb runs when neither `--views` nor `--suite` names one: `bench` measures the
///        frame budget's places and `check` walks a route as well.
SuiteRun chooseBenchViews(Disk::FileSystem& disk, const ToolLine& line, std::string_view ownSuite, Framed& framed);

/// The one place a `SessionRequest` is built: the stops as the command's row holds them, the setup the line
/// framed, and what every run reads off the line besides. A verb that wants more — a suite, a file to write —
/// says so on what comes back.
///
/// **Takes the frame whole**, so the setup lives in the request alone from here on: a verb that changed its
/// `Framed` after this would change a copy nothing reads.
HostedRun sessionFor(const Command& command, Framed framed, std::vector<Stop> stops);

/// Each verb's plan takes the line's `framed` whole (`frameFrom` in the executable) and changes it as the verb
/// asks before `sessionFor` takes it.
///
/// What `scene` runs: each place held still, walked twice, its scene digested or searched for `--find`.
HostedRun planScene(const Command& command, Framed framed);

/// What `shot` runs, and what it writes: every picture it asks for under `mOut`, each held to its rule.
struct ShotPlan {
    /// A picture and the stop that writes it, by name.
    struct Asked {
        std::string mStop;
        WrittenPicture mPicture;
    };

    HostedRun mRun;
    std::filesystem::path mOut;
    std::vector<Asked> mPictures;
};

/// Of the pictures a shot `asked`, those of the stops the run stood at, in the order asked: a stop `passedOver`
/// wrote none, in this run or in the one it is compared against, so its pictures are no part of what moved.
std::vector<WrittenPicture> picturesStood(
    std::span<const ShotPlan::Asked> asked,
    std::span<const std::string> passedOver
);

/// What `shot` runs. The frame is judged by its hashes where they can judge it, and by its picture where the
/// wavelet composed it and nothing upscaled it; a doll and a tile are always denoised.
ShotPlan planShot(const Command& command, Framed framed);

/// What `bench` runs: the suite's places for its span, nothing written and nothing hashed unless asked. Throws
/// for `--pictures` with no `--out` to write them into.
HostedRun planBench(const Command& command, Framed framed);

/// What `view` runs: the one place the line names, on the wall, until the window is closed or `--frames`
/// have been drawn.
HostedRun planView(const Command& command, Framed framed);

/// What `check` runs: every check that can be asked at each place of its suite, under the queue held
/// `sCheckHoldMs` behind the host unless the line names its own hold, and every picture a stop can write at
/// the first place, into `outOf`.
HostedRun planCheck(const Command& command, Framed framed);

/// What `tour` runs: no stop until the world stands, where `readMap` reads what the content holds and the route
/// is planned from it (`planTour`) under the line's pacing, the world's own timescale and `[interiors]`'s rooms,
/// printed, and its `--legs` flown; or nothing flown under `--plan`. A leg that fails is recorded and the
/// next begins.
HostedRun planTourRun(const Command& command, Framed framed, std::function<WorldMap()> readMap);

/// What `noise` runs, and what it is judged by afterwards.
struct NoiseRun {
    HostedRun mRun;

    /// The stops as planned, which the run flies under its verb's row (`mRun`'s own copy, frozen there), and
    /// which pictures each side is judged from.
    NoisePlan mPlan;

    /// Where the pictures and the record go.
    std::filesystem::path mFolder;
};

/// What `noise` runs: its suite's places, each place's pictures (`planNoise`) under the line's legs, both sides
/// where `--versus` names one, the renderer made for the most rays either side traces, every picture kept.
NoiseRun planNoiseRun(const Command& command, Framed framed);

/// What `film` runs, and what it encodes afterwards.
struct FilmRun {
    HostedRun mRun;
    FilmPlan mPlan;

    /// Where the takes' frames are written, numbered through the film.
    std::filesystem::path mFrames;
};

/// What `film` runs: the keys `--keys` names split into takes and timed (`planFilm`), stepped at the film's
/// own rate, settled and at native under the line's upscaler. Throws where the line names no keys or no
/// upscaler.
FilmRun planFilmRun(const Command& command, Framed framed);

/// What a `shot` and a `bench --out` write their frames' hashes to, beside the pictures, and read a
/// reference's from, in the directory `--against` names.
inline constexpr std::string_view sRunHashes = "hashes.csv";

/// What `nav` tries the navigator with.
struct NavAsk {
    NavMode mMode = NavMode::Edges;

    /// It takes one tile, or builds one place, in this many.
    std::uint32_t mEvery = 1;

    /// The folder it builds the world's tiles in.
    std::filesystem::path mStore;

    /// The one cell it is asked of, or none for every one.
    CellAddress mOnly;

    NavPart mPart{};

    /// The file written once the world's tiles are prepared and the first place is asked, or none: what the other
    /// parts wait for, which would each prepare the same tiles beside this one.
    std::filesystem::path mBegun;

    WalkList mList;
};

/// What `nav` runs: a hosted game that draws as little as it can, and what is asked of it.
struct NavPlan {
    HostedRun mRun;
    NavAsk mAsk;
    std::filesystem::path mOut;
};

NavPlan planNav(const Command& command, Framed framed);
} // namespace RtxTool
