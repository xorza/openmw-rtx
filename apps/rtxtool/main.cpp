#include <algorithm>
#include <array>
#include <cassert>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <format>
#include <memory>
#include <optional>
#include <ostream>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <boost/program_options/errors.hpp>
#include <boost/program_options/parsers.hpp>
#include <boost/program_options/variables_map.hpp>

#include <apps/openmw/mwrender/rtx/run/rtxbackend.hpp>
#include <apps/openmw/mwrender/rtx/run/rtxsettings.hpp>
#include <apps/openmw/mwrender/rtx/run/runsetup.hpp>
#include <apps/rtxtool/hosted/gameflags.hpp>
#include <apps/rtxtool/hosted/hosted.hpp>
#include <apps/rtxtool/hosted/worldmap.hpp>
#include <apps/rtxtool/instruments/drivercache.hpp>
#include <apps/rtxtool/instruments/reportfile.hpp>
#include <apps/rtxtool/line/framed.hpp>
#include <apps/rtxtool/line/harnessfolder.hpp>
#include <apps/rtxtool/line/options.hpp>
#include <apps/rtxtool/line/plans.hpp>
#include <apps/rtxtool/line/runfolder.hpp>
#include <apps/rtxtool/line/toolline.hpp>
#include <apps/rtxtool/line/verbs.hpp>
#include <apps/rtxtool/model/benchrun.hpp>
#include <apps/rtxtool/model/blockfile.hpp>
#include <apps/rtxtool/model/exitstatus.hpp>
#include <apps/rtxtool/model/film.hpp>
#include <apps/rtxtool/model/frametraces.hpp>
#include <apps/rtxtool/model/hourdescription.hpp>
#include <apps/rtxtool/model/linerefused.hpp>
#include <apps/rtxtool/model/navbuild.hpp>
#include <apps/rtxtool/model/navpremises.hpp>
#include <apps/rtxtool/model/navrecord.hpp>
#include <apps/rtxtool/model/pictureshelf.hpp>
#include <apps/rtxtool/model/runidentity.hpp>
#include <apps/rtxtool/model/viewfile.hpp>
#include <apps/rtxtool/pictures/compare.hpp>
#include <apps/rtxtool/pictures/noise.hpp>
#include <components/common/language/asserts.hpp>
#include <components/common/language/result.hpp>
#include <components/common/vitals/deedlog.hpp>
#include <components/crashcatcher/crashinstall.hpp>
#include <components/debug/debuglog.hpp>
#include <components/disk/filesystem.hpp>
#include <components/files/configurationmanager.hpp>
#include <components/files/conversion.hpp>
#include <components/files/fixedpath.hpp>
#include <components/nav/corpus/tilecorpus.hpp>
#include <components/platform/platform.hpp>
#include <components/platform/process.hpp>
#include <components/platform/wholefile.hpp>
#include <components/rtx/base/error.hpp>
#include <components/rtx/frame/reconstruction.hpp>
#include <components/rtx/frame/renderprofile.hpp>
#include <components/rtx/preprocess/passkit/contentpass.hpp>
#include <components/rtx/renderer/memoryprices.hpp>
#include <components/rtx/renderer/renderer.hpp>
#include <components/rtx/renderer/rendereroptions.hpp>
#include <components/settings/settings.hpp>
#include <components/settings/values.hpp>
#include <components/sky/weather.hpp>
#include <components/startup/logging.hpp>
#include <components/threads/threadsystem.hpp>
#include <components/version/version.hpp>
#include <components/vitals/board.hpp>
#include <components/vitals/watch/watch.hpp>

namespace RtxTool {
namespace {
namespace bpo = boost::program_options;

constexpr std::string_view applicationName = "RtxTool";

/// Opens the log, loads the settings and hands the crash catcher where reports go and how long without a
/// frame is a hang: the game's own sequence (`parseOptions` in `apps/openmw/main.cpp`), so a hang here is
/// reported as one in the game is.
void startLogAndSettings(Disk::FileSystem& disk, const Files::ConfigurationManager& config) {
    Startup::setupLogging(config.getLogPath(), config.getUserDataPath(), applicationName);
    Log(Debug::Info) << Version::getOpenmwVersionDescription();

    Settings::Manager::load(disk, config);
    Crash::setHangLimit(std::chrono::seconds(Settings::general().mCrashHangSeconds));
}

/// The layers a run that will be measured or compared gets: none unless it asked, whatever the build default
/// is. They cost a tenth to half the frame rate, and GPU-assisted validation instruments every shader, so a
/// number or a picture taken under them is wrong rather than missing.
Rtx::ValidationOptions validationForMeasuring(const Rtx::ValidationOptions& named) {
    return named.mDemanded ? named : Rtx::ValidationOptions{};
}

/// The whole of a `Framed`, from the command line: the window's settings and the renderer's setup, read once,
/// so that no verb splits the line again by hand. **It writes no setting and asks nothing of the process**:
/// what the line asks of either is in `Framed::mAsks`, for the run's host. Here and not beside the plans,
/// because it derives the ray tracer's settings through the game's own rule (`MWRender::RtxSettings`), which a
/// test binary that links no game cannot reach; a plan is handed what this framed.
Framed frameFrom(const Command& command) {
    const ToolLine::Frame& line = command.mLine.mFrame;

    // A window is the played game with the walls off, so what the player set stands unless an option was
    // typed over it; every other command states its frame, so two runs of it are one run whatever a
    // settings file says. Vertical sync excepted, which no run keeps (`WindowRequest::writeSettings`).
    const bool watched = command.mVerb == Verb::View;

    Framed framed;
    framed.mWindow.mWidth = line.mSize.mWidth;
    framed.mWindow.mHeight = line.mSize.mHeight;
    framed.mWindow.mFieldOfView = line.mFieldOfView;
    if (watched) {
        framed.mWindow.keepPlayersLimit();
    }
    framed.mDay = line.mDay.mValue;

    // The settings the ray tracer reads, from one source and through the game's one derivation: the line's
    // where it names them, else the player's for a window or the shipped defaults' for a measured run
    // (`overLine`).
    const MWRender::RtxSettingValues values = overLine(line, [&] {
        if (watched) {
            return MWRender::RtxSettingValues::fromRegistry();
        }
        const MWRender::RtxSettingValues measured = measuredSettings(command.mShipped, line);
        return command.mVerb == Verb::Tour ? touredSettings(command.mShipped, measured) : measured;
    }());

    framed.mAsks.mGroundcover = values.mGroundcover;
    framed.mAsks.mHangLimit = line.mHangLimit;
    framed.mAsks.mHugePages = line.mTransparentHugePages;

    const MWRender::RtxSettings derived = MWRender::RtxSettings::derive(values);
    framed.mSetup.mMirror = derived.mMirror;

    // **The layers the command's row says, unless the line names some**: `VerbPolicy`.
    const Rtx::ValidationOptions& validation = command.mLine.mValidation;
    framed.mSetup.mRun.mValidation
        = policyOf(command.mVerb).mUse != FrameUse::Looked ? validationForMeasuring(validation) : validation;
    framed.mSetup.mShaders = command.mShaders;
    framed.mSetup.mKernels = Rtx::KernelSet::Every;
    framed.mSetup.mRun.mMemoryBudget = line.mMemoryBudget;
    framed.mSetup.mCacheBudget = line.mCacheBudget;
    framed.mSetup.mRun.mPipelineCode = line.mPipelineCode;
    framed.mSetup.mContentStore = findStoresFolder(line.mContentCache, command.mConfig.getCachePath());
    if (framed.mSetup.mContentStore.has_value()) {
        *framed.mSetup.mContentStore /= Rtx::sContentStoreFolder;
    }

    Rtx::RenderProfile& profile = framed.mSetup.mRun.mProfile;
    profile.mRadianceWidth = policyOf(command.mVerb).radianceWidth();
    profile.mShow = line.mShow;
    profile.mExposure = line.mExposure;
    profile.mStressOverlapMs = line.mHold.mValue ? sCheckHoldMs : 0.0;
    profile.mSpecializeKernels = line.mVariants;
    profile.mReconstruction = line.mReconstruction;
    derived.applyTo(profile);

    if (watched) {
        framed.mAsks.mMenuBounces = HostAsks::MenuBounces{ .mIndirectLighting = derived.mIndirectLighting,
            .mBounceRays = static_cast<std::int32_t>(derived.mBounceRays) };
    }

    return framed;
}

ExitStatus runListViews(Disk::FileSystem& disk) {
    for (const View& view : loadViews(disk, viewsFile())) {
        Startup::getRawStdout() << "  " << view.mPlace.mName << "\n      " << view.mPlace.mStand.mCell.getSpelling();

        // A place that fixes a condition is a different frame from the same camera at noon
        // under a clear sky, and this listing is how a view is found.
        if (view.mPlace.mSky.mHour.has_value()) {
            Startup::getRawStdout() << " at " << describeHour(*view.mPlace.mSky.mHour);
        }

        if (view.mPlace.mSky.mWeather.has_value()) {
            Startup::getRawStdout() << " in " << Sky::nameOf(*view.mPlace.mSky.mWeather);
        }

        Startup::getRawStdout() << "\n      " << view.mPlace.mNote << '\n';
    }

    return ExitStatus::Passed;
}

ExitStatus commandInfo(const Command& command) {
    if (command.mLine.mFolders) {
        const Files::FixedPath<> game("openmw");
        Startup::getRawStdout() << "config " << Files::pathToUnicodeString(game.getUserConfigPath()) << '\n'
                                << "data " << Files::pathToUnicodeString(game.getUserDataPath()) << '\n';
        return ExitStatus::Passed;
    }

    const Rtx::ValidationOptions& validation = command.mLine.mValidation;

    // A one-pixel target: this reports on a device rather than drawing with it. The shaders are still named,
    // because standing a renderer up compiles one and a build whose shaders are missing should say so here.
    // No pipeline cache, as no verb of this tool keeps one: `RtxRenderer` says why a measured run compiles
    // from source.
    try {
        const std::unique_ptr<Rtx::Renderer> renderer = MWRender::createBackend(
            command.mBackend, command.mThreads, command.mDisk,
            Rtx::RendererOptions{
                .mShaders = command.mShaders,
                .mWidth = 1,
                .mHeight = 1,
                .mRun = { .mValidation = validation },
            }
        );
        Startup::getRawStdout() << renderer->describeDevice() << '\n';
        if (command.mLine.mPrices) {
            Startup::getRawStdout() << '\n'
                                    << Rtx::describe(renderer->priceMemory()) << '\n'
                                    << Rtx::describe(std::span<const Rtx::CopyRate>(renderer->measureCopies()));
        }
        return ExitStatus::Passed;
    } catch (const Rtx::Unsupported& obstacle) {
        Startup::getRawStdout() << obstacle.what() << '\n';
        return ExitStatus::Failed;
    }
}

/// What the renderer was handed at each place, without looking at what it drew. Walked twice: a second
/// whole-graph walk should add nothing, and the report says what it added.
ExitStatus commandScene(const Command& command) {
    return runHosted(command, planScene(command, frameFrom(command))).mExitStatus;
}

/// The pictures of each place, taken headless: the frame, and the doll, the tile and the sheet where asked
/// for. The world a player stands in and not one staged here: the cells are read by `MWWorld::Scene`, the
/// people dressed by `NpcAnimation` and the sky reported by `MWWorld::WeatherManager`. Every view under
/// `--views`, with `--against` saying which pictures a change moved.
///
/// The frame is judged by its hashes, not its pixels: every frame of a stop is hashed as a `bench --out`
/// hashes one into `hashes.csv`, and `--against` compares that table first (`FrameHashes` says why a picture
/// past an upscaler cannot be the verdict). The tile, the doll and the sheet are traced without one and
/// compared as pictures.
ExitStatus commandShot(const Command& command) {
    ShotPlan plan = planShot(command, frameFrom(command));
    const std::filesystem::path& against = command.mLine.mAgainst;

    if (const Result<void, std::string> checked = checkAgainst(command.mDisk, plan.mOut, against); !checked.isOk()) {
        throw std::runtime_error(checked.error());
    }

    plan.mRun.mRequest.mKeepsPictures = !against.empty();

    // Compared whatever the session answered, because a moved frame is what fails it, and
    // the run where something moved is the run whose tiles, dolls and sheets are wanted.
    const SessionResult ran = runHosted(command, std::move(plan.mRun));
    const std::vector<WrittenPicture> stood = picturesStood(plan.mPictures, ran.mPassedOver);
    return worseOf(ran.mExitStatus, compareRuns(command.mDisk, ran.mShelf, plan.mOut, against, stood));
}

ExitStatus commandBench(const Command& command) {
    HostedRun run = planBench(command, frameFrom(command));

    if (const std::optional<std::filesystem::path>& out = command.mLine.mOut; out.has_value()) {
        if (const Result<void, std::string> checked = checkAgainst(command.mDisk, *out, command.mLine.mAgainst);
            !checked.isOk()) {
            throw std::runtime_error(checked.error());
        }
    }

    return runHosted(command, std::move(run)).mExitStatus;
}

/// A window on a place, with the game running behind it.
///
/// The game and not a camera of this tool's own: a window is for seeing how something moves and whether an
/// artefact is a still or a shimmer, which are questions about the frame a player gets. So the player flies
/// it, with their own controls and console, in a body with every stat at 255, a Speed of 2000, level 255 and
/// ten million gold, and the frame rate on the title. Collision comes off, because a view file's coordinates
/// are where a camera stands rather than where a body fits.
ExitStatus commandView(const Command& command) {
    return runHosted(command, planView(command, frameFrom(command))).mExitStatus;
}

/// Every claim the tree makes about what the renderer is handed and what it draws, asked of a real game at
/// each place of a suite: a claim proved against a world of this tool's own would be about a world nobody
/// plays.
ExitStatus commandCheck(const Command& command) {
    return runHosted(command, planCheck(command, frameFrom(command))).mExitStatus;
}

/// How noisy the frame a player sees is, against sixteen frames averaged, and how far what it converges to
/// stands from the truth, at each place of a suite: five pictures of each place, in one run, and a verdict.
///
/// The reference averages `sNoiseReferenceFrames` frames traced unfiltered and jittered, from the white hash
/// (a sequence no other picture draws from) and at no texture level epsilon, and is written as the renderer
/// summed it, at sixteen bits and undithered (`Actions::Capture::Of::Deep`), so no byte stands under the
/// bias. The bar averages as many frames as the frame's history holds samples a shown pixel, at most
/// `sNoiseBarFrames`, unfiltered (`NoiseFrame::mBar`). The frame is the run's own after the warm-up, upscaled
/// as the run is, or after flying in with `--strafe` or `--walk` (`Stand::approachFrom`); the reference and
/// the bar are traced with no upscaler at its output size, so an upscaled frame is held to the picture it
/// stands for. The bar's limit and the frame's mean are `sNoiseMeanDraws` draws each, as pictures shown and
/// averaged as bytes, so both spreads are measured alike. Every stop at a place draws samples of its own
/// (`sNoiseSampleStride`), and every picture but the reference holds the exposure the reference ended on.
///
/// With `--versus`, a second side follows at each place: its frame and mean at the first side's draws, and
/// its own reference, bar and limit only where its unfiltered frames trace otherwise, so an A/B of a switch
/// only the filters read traces the shared half once.
///
/// Judged against the bar and not a number: a frame is as clean as the bar when it stands no further from its
/// own mean than the bar from its limit, by the mean and the 99th percentile (`judgeNoise`).
ExitStatus commandNoise(const Command& command) {
    NoiseRun noise = planNoiseRun(command, frameFrom(command));
    const NoisePlan& plan = noise.mPlan;
    const std::filesystem::path& folder = noise.mFolder;

    // The other side, where the line names one: the frame and its mean again with one switch
    // of the reconstruction changed, at the same draws (`ToolOptions::versus`).
    const std::string& asked = command.mLine.mNoise.mAsked;
    const bool versus = command.mLine.mNoise.mVersus.has_value();

    // An earlier run's record goes before this one draws, so a run that ends before it judges
    // leaves none to be read as its own.
    const std::filesystem::path record = folder / sNoiseRecord;
    requireGone(command.mDisk, record);

    const SessionResult ran = runHosted(command, std::move(noise.mRun));
    if (ran.mExitStatus != ExitStatus::Passed) {
        return ran.mExitStatus;
    }
    // A run that passed made its renderer, which noted the extents it traced at.
    assert(ran.mTraced.has_value());
    const PictureShelf& drawn = ran.mShelf;

    // What the session settled the bars' stops to, from the extents the run was traced at.
    const std::uint32_t barFrames = plan.mBar.under(*ran.mTraced);
    std::array<std::vector<NoiseFigures>, 2> measured;
    ExitStatus judged = judgeNoise(drawn, folder, sidesStood(plan.mSides, ran.mPassedOver), barFrames, measured[0]);
    if (versus) {
        Startup::getRawStdout() << std::format(
            "versus --{}{}{}\n", asked, plan.mOwnBar ? ", against a bar of its own" : "",
            plan.mOwnReference ? " and a reference of its own" : ""
        );
        judged = worseOf(
            judged, judgeNoise(drawn, folder, sidesStood(plan.mVersusSides, ran.mPassedOver), barFrames, measured[1])
        );
    }

    const std::span<const std::vector<NoiseFigures>> written(measured.data(), versus ? 2 : 1);
    if (const Result<void, std::string> wrote = writeNoiseRecord(command.mDisk, record, written); !wrote.isOk()) {
        Startup::getRawStdout() << wrote.error() << '\n';
        return ExitStatus::Failed;
    }
    return judged;
}

/// A film of the keys a window wrote: every take drawn headless, its frames numbered through the film, then
/// encoded. The plan comes first, whatever follows: a film is an hour of rendering, and a key too far away
/// shows in the lengths before a frame is drawn. Stepped at the film's own rate, settled and natively
/// reconstructed (`sFilmUpscale`), with the layers off unless named: the world moves a frame's worth between
/// frames, no cell arrives on screen, and every pixel is traced.
ExitStatus commandFilm(const Command& command) {
    FilmRun film = planFilmRun(command, frameFrom(command));
    const FilmPlan& plan = film.mPlan;
    Startup::getRawStdout() << describePlan(plan) << std::flush;
    if (command.mLine.mFilm.mPlan) {
        return ExitStatus::Passed;
    }

    const std::filesystem::path& frames = film.mFrames;
    if (const std::size_t cleared = clearFrames(command.mDisk, frames); cleared > 0) {
        Startup::getRawStdout() << std::format("cleared {} frames of the last film\n", cleared);
    }

    if (const ExitStatus status = runHosted(command, std::move(film.mRun)).mExitStatus; status != ExitStatus::Passed) {
        return status;
    }

    std::filesystem::path video = outOf(command) / command.mLine.mKeys.stem();
    video += ".mp4";
    const std::string encode = encodeCommand(frames, video, plan.getFrames(), plan.mPacing.getRate());
    if (!command.mLine.mFilm.mEncode) {
        Startup::getRawStdout() << "\nthe frames are in " << Files::pathToUnicodeString(frames) << "; to encode them:\n"
                                << encode << '\n';
        return ExitStatus::Passed;
    }

    Startup::getRawStdout() << "\nencoding: " << encode << '\n' << std::flush;
    if (!Platform::Process::runShell(encode).succeeded()) {
        Startup::getRawStdout() << "the encoder failed; the frames are in " << Files::pathToUnicodeString(frames)
                                << '\n';
        return ExitStatus::Failed;
    }

    Startup::getRawStdout() << "the film is " << Files::pathToUnicodeString(video) << '\n';
    return ExitStatus::Passed;
}

/// A tour of the content that loaded: its route planned where the world stands, printed, and flown leg by
/// leg, or nothing flown under `--plan`.
ExitStatus commandTour(const Command& command) {
    return runHosted(command, planTourRun(command, frameFrom(command), readWorldMap)).mExitStatus;
}

/// What `nav` writes of each half of it, and reads again under `--against`.
constexpr std::string_view sEdgesRecord = "edges.cfg";
constexpr std::string_view sWalksRecord = "walks.cfg";

/// The edges a larger walker has a way over and a smaller has none, which `nav --join` reads of each part.
constexpr std::string_view sCrossedRecord = "crossed.cfg";

/// The meshes of each place `nav --build` built, which a later one compares.
constexpr std::string_view sMeshesRecord = "meshes.cfg";

/// What `nav` was timed at, for `omw record`.
constexpr std::string_view sNavRecord = "nav.jsonl";

/// How many of the worst a run prints: past them the record is what is read.
constexpr std::size_t sNavPrinted = 40;

void printSome(const std::string_view what, const std::span<const std::string> lines) {
    if (lines.empty()) {
        return;
    }
    Startup::getRawStdout() << std::format("\n{} {}:\n", lines.size(), what);
    for (const std::string& line : lines.first(std::min(lines.size(), sNavPrinted))) {
        Startup::getRawStdout() << "  " << line << '\n';
    }
}

std::vector<std::string> linesOf(const std::span<const EdgeNoted> edges) {
    std::vector<std::string> lines;
    lines.reserve(edges.size());
    for (const EdgeNoted& edge : edges) {
        lines.push_back(
            std::format("{}, {}: {}-{} {}", edge.mCell, edge.mWalker, edge.mEdge.mFrom, edge.mEdge.mTo, edge.mWhy)
        );
    }
    return lines;
}

/// Writes the tiles `nav` was asked to take, for a bench to build.
ExitStatus reportTiles(
    Disk::FileSystem& disk,
    const std::filesystem::path& path,
    const std::span<const Nav::CorpusTile> tiles
) {
    if (tiles.empty()) {
        Startup::getRawStdout() << "no tile was taken: the content has none where the line asks\n";
        return ExitStatus::Failed;
    }
    if (const Result<void, Platform::IoError> written = Nav::writeCorpus(disk, path, tiles); !written.isOk()) {
        Startup::getRawStdout() << std::format(
            "{} could not be written: {}\n", Files::pathToUnicodeString(path), written.error().mCode.message()
        );
        return ExitStatus::Failed;
    }
    std::size_t meshes = 0;
    for (const Nav::CorpusTile& tile : tiles) {
        meshes += tile.mSizes.size();
    }
    Startup::getRawStdout() << std::format(
        "{} grounds of {} meshes are in {}\n", tiles.size(), meshes, Files::pathToUnicodeString(path)
    );
    return ExitStatus::Passed;
}

/// Writes `lines` under what `command` ran as, `identity`, for `omw record`.
ExitStatus writeNavRecord(
    const Command& command,
    const RunIdentity& identity,
    const std::filesystem::path& out,
    const std::string_view lines
) {
    const ToolLine& line = command.mLine;
    const NavPremises premises{ .mKind = line.mNav.mMode == NavMode::Build ? "build" : "ask",
        .mIdentity = identity,
        .mAsserts = Common::sAssertsOn,
        .mCpus = Platform::Process::usableCpuCount(),
        .mCell = line.mPlaces.mCell.empty() ? std::string() : line.mPlaces.mCell.getSpelling(),
        .mEvery = line.mNav.mEvery };
    const Result<void, std::string> written
        = writeReport(command.mDisk, out / sNavRecord, recordHeaderLine(premises) + std::string(lines));
    if (!written.isOk()) {
        Startup::getRawStdout() << written.error() << '\n';
        return ExitStatus::Failed;
    }
    return ExitStatus::Passed;
}

/// Writes a record of `nav` whole or says why not: one cut short reads as fewer places asked, and passes.
ExitStatus writeRecord(Disk::FileSystem& disk, const std::filesystem::path& path, const std::string& text) {
    if (const Result<void, std::string> written = writeReport(disk, path, text); !written.isOk()) {
        Startup::getRawStdout() << written.error() << '\n';
        return ExitStatus::Failed;
    }
    return ExitStatus::Passed;
}

ExitStatus writeEdges(Disk::FileSystem& disk, const EdgesRecord& record, const std::filesystem::path& out) {
    return worseOf(
        writeRecord(disk, out / sEdgesRecord, describeEdges(record.mEdges)),
        writeRecord(disk, out / sCrossedRecord, describeNoted(record.mCrossed))
    );
}

/// Prints the verdict on what was asked, against an earlier run's where there is one.
ExitStatus judgeEdges(const EdgesRecord& record, const std::optional<BlockFile>& before) {
    printSome(
        "edges a larger walker has a way over and a smaller has none, from the same places", linesOf(record.mCrossed)
    );
    std::vector<std::string> worse;
    if (before.has_value()) {
        const std::vector<EdgesAsked> was = readEdges(*before);
        worse = linesOf(findWorse(record.mEdges, was));
        Startup::getRawStdout() << "\nbefore:\n" << summarizeEdges(was);
        printSome("better than before", linesOf(findBetter(record.mEdges, was)));
    }
    printSome("worse than before", worse);
    if (!record.mCrossed.empty()) {
        return ExitStatus::Failed;
    }
    return worse.empty() ? ExitStatus::Passed : ExitStatus::Differed;
}

/// Writes what `nav --build` built and prints it, and the meshes that moved since an earlier run's where there is one.
ExitStatus judgeBuild(
    Disk::FileSystem& disk,
    const NavBuild& build,
    const std::filesystem::path& out,
    const std::optional<BlockFile>& before
) {
    Startup::getRawStdout() << '\n' << describeBuild(build);
    if (const ExitStatus written = writeRecord(disk, out / sMeshesRecord, describeMeshes(build.mPlaceMeshes));
        written != ExitStatus::Passed) {
        return written;
    }
    if (!before.has_value()) {
        return ExitStatus::Passed;
    }

    const std::vector<PlaceMoved> places = findMoved(build.mPlaceMeshes, readMeshes(*before));
    std::size_t meshes = 0;
    std::vector<std::string> lines;
    lines.reserve(places.size());
    for (const PlaceMoved& place : places) {
        meshes += place.mMoved;
        lines.push_back(std::format("{}: {} of {}", place.mPlace, place.mMoved, place.mMeshes));
    }
    Startup::getRawStdout() << std::format("{} meshes moved\n", meshes);
    printSome("places have meshes that moved", lines);
    return places.empty() ? ExitStatus::Passed : ExitStatus::Differed;
}

ExitStatus joinParts(const Command& command, const std::optional<BlockFile>& before) {
    const std::filesystem::path out = outOf(command);
    requireFolder(command.mDisk, out);
    std::vector<EdgesRecord> parts;
    parts.reserve(command.mLine.mNav.mJoined.size());
    for (const std::filesystem::path& part : command.mLine.mNav.mJoined) {
        parts.push_back(
            { .mEdges = readEdges(BlockFile::load(command.mDisk, part / sEdgesRecord)),
                .mCrossed = readNoted(BlockFile::load(command.mDisk, part / sCrossedRecord)) }
        );
    }
    const EdgesRecord whole = joinEdges(std::move(parts));
    if (writeEdges(command.mDisk, whole, out) != ExitStatus::Passed) {
        return ExitStatus::Failed;
    }
    // Parts take the CPU from each other, so none is timed, and an earlier run's times are not this one's.
    requireGone(command.mDisk, out / sNavRecord);
    if (whole.mEdges.empty()) {
        Startup::getRawStdout() << "nothing was tried: no part asked an edge\n";
        return ExitStatus::Failed;
    }
    Startup::getRawStdout() << '\n' << summarizeEdges(whole.mEdges);
    return judgeEdges(whole, before);
}

/// The navigator tried without a hand: the mesh asked every edge of the content's own pathgrids, for each size, or
/// walkers sent over the legs of `walks.cfg`. An edge may fail for good reason, so a run is judged by an earlier one's.
ExitStatus commandNav(const Command& command) {
    const NavMode mode = command.mLine.mNav.mMode;

    // Read before the run, which takes minutes and may write over it.
    const std::filesystem::path& against = command.mLine.mAgainst;
    std::optional<BlockFile> before;
    if (!against.empty()) {
        before = BlockFile::load(
            command.mDisk,
            against
                / (mode == NavMode::Walkers      ? sWalksRecord
                        : mode == NavMode::Build ? sMeshesRecord
                                                 : sEdgesRecord)
        );
    }
    if (mode == NavMode::Join) {
        return joinParts(command, before);
    }

    NavPlan plan = planNav(command, frameFrom(command));
    const std::filesystem::path out = plan.mOut;
    const RunIdentity identity = plan.mRun.mRequest.mIdentity;
    NavResult result = runNav(command, std::move(plan));
    const EdgesRecord record = joinEdges({ std::move(result.mAsked) });
    ExitStatus written = ExitStatus::Passed;
    if (mode == NavMode::Edges) {
        written = writeEdges(command.mDisk, record, out);
    } else if (mode == NavMode::Walkers) {
        written = writeRecord(command.mDisk, out / sWalksRecord, describeWalks(result.mWalks));
    }
    if (written != ExitStatus::Passed) {
        return written;
    }
    if (!result.mDone) {
        Startup::getRawStdout() << "the run ended before its last place\n";
        return ExitStatus::Failed;
    }
    if (mode == NavMode::Tiles) {
        return reportTiles(command.mDisk, command.mLine.mNav.mTiles, result.mTiles);
    }
    if (result.mBuild.has_value()) {
        return worseOf(
            writeNavRecord(command, identity, out, recordBuildLine(*result.mBuild)),
            judgeBuild(command.mDisk, *result.mBuild, out, before)
        );
    }
    if (command.mLine.mNav.mPart.has_value()) {
        return ExitStatus::Passed;
    }
    if (record.mEdges.empty() && result.mWalks.empty()) {
        Startup::getRawStdout() << "nothing was tried: no pathgrid and no leg is where the line asks\n";
        return ExitStatus::Failed;
    }
    if (mode == NavMode::Walkers) {
        Startup::getRawStdout() << '\n' << summarizeWalks(result.mWalks);
        std::vector<std::string> worse;
        if (before.has_value()) {
            const std::vector<WalkMet> was = readWalksMet(*before);
            Startup::getRawStdout() << "before: " << summarizeWalks(was);
            printSome("better than before", findBetter(result.mWalks, was));
            worse = findWorse(result.mWalks, was);
        }
        printSome("worse than before", worse);
        return worse.empty() ? ExitStatus::Passed : ExitStatus::Differed;
    }
    Startup::getRawStdout() << '\n' << summarizeEdges(record.mEdges) << result.mQuestions.describe();
    if (writeNavRecord(command, identity, out, result.mQuestions.toRecord()) != ExitStatus::Passed) {
        return ExitStatus::Failed;
    }
    return judgeEdges(record, before);
}

/// One command: the line `--help` prints for it, and what it does. Identified by enum and not by name, because
/// `verbs.hpp` holds the names and an option says which commands read it in the same terms, so a command whose
/// options nothing reaches cannot drift in.
struct CommandRow {
    Verb mVerb;
    std::string_view mSummary;
    ExitStatus (*mRun)(const Command&);
};

/// Every command there is, in the order `--help` prints them and the enum counts them. One list and not two, so
/// a verb cannot be a command nobody can find or a line of help nothing answers.
constexpr std::array<CommandRow, static_cast<std::size_t>(Verb::Count)> sCommands{
    CommandRow{ Verb::Info, "report the device this renderer would run on", commandInfo },
    CommandRow{ Verb::Scene, "read a place and report what the renderer would be handed", commandScene },
    CommandRow{ Verb::Shot, "the pictures of a place, with no window: the frame, a doll, a map tile, a texture sheet",
        commandShot },
    CommandRow{ Verb::View, "open a window on a place and fly around it", commandView },
    CommandRow{ Verb::Bench, "time a run of frames at each place of a suite", commandBench },
    CommandRow{
        Verb::Check, "assert what the renderer is handed and what it draws, at every place of a suite", commandCheck },
    CommandRow{ Verb::Film, "fly through the keys `view --keys` wrote, into frames and a video", commandFilm },
    CommandRow{ Verb::Noise,
        "how noisy the frame is against 16 frames averaged, and how biased, at every place of a suite", commandNoise },
    CommandRow{ Verb::Tour,
        "fly over every land cell the content names and through its largest rooms, and report every fault met "
        "where it was met",
        commandTour },
    CommandRow{ Verb::Nav,
        "ask the navigator every edge of the content's pathgrids, send walkers over chosen legs, or build and time "
        "the world's tiles",
        commandNav },
};

static_assert(
    [] {
        for (std::size_t at = 0; at < sCommands.size(); ++at) {
            if (static_cast<std::size_t>(sCommands[at].mVerb) != at) {
                return false;
            }
        }
        return true;
    }(),
    "a command out of the enum's order"
);

void printUsage(const bpo::options_description& options) {
    Startup::getRawStdout() << "Drives the experimental ray tracing renderer without the game window.\n\n"
                               "Usage: openmw-rtxtool <command> [options]\n\n"
                               "Commands:\n";

    for (const CommandRow& row : sCommands) {
        Startup::getRawStdout() << std::format("  {:<8} {}\n", verbName(row.mVerb), row.mSummary);
    }

    Startup::getRawStdout()
        << "\nWith no arguments at all: a window on the ship at Seyda Neen, where the game starts.\n"
           "The player's configuration is read and never written: what the engine saves on its way\n"
           "out -- its settings, its log, its key bindings, its Lua storage -- goes to a directory of\n"
           "this tool's own under the cache path.\n\n"
        << options;
}

ExitStatus dispatch(std::int32_t argc, char* argv[]) {
    Platform::init();

    // The verb is taken off the command line rather than declared positional:
    // `ConfigurationManager::readConfiguration` looks every key of the variables map up in the description,
    // so a hidden positional makes it throw. With no verb, a window is what this is for.
    const bool hasVerb = argc >= 2 && argv[1][0] != '-';
    const std::string_view command = hasVerb ? argv[1] : "view";

    const ToolOptions options
        = makeOptions(Rtx::sValidationByDefault ? Rtx::ValidationLevel::Sync : Rtx::ValidationLevel::Off, gameFlags());

    // Boost skips the first token as the program name; with a verb, that token is the verb. The parsed line
    // is held because a variables map cannot tell an option somebody wrote from one `openmw.cfg` set or one
    // that came back defaulted, and a command has to refuse the first.
    const bpo::parsed_options line = hasVerb
        ? bpo::command_line_parser(argc - 1, argv + 1).options(options.mDescription).run()
        : bpo::command_line_parser(argc, argv).options(options.mDescription).run();

    bpo::variables_map variables;
    bpo::store(line, variables);
    bpo::notify(variables);

    if (variables["help"].as<bool>()) {
        printUsage(options.mDescription);
        return ExitStatus::Passed;
    }

    Disk::FileSystem disk;
    Disk::FileSystem gameDisk;
    Files::ConfigurationManager config(disk);

    // Before the chain is walked, because this is the directory the engine writes into
    // (`ownConfigDirectory`); the log below lands there too.
    const std::filesystem::path own = ownConfigDirectory(config, nameThisRun());
    sweepAllButLiveRuns(disk, own.parent_path());
    adoptConfigDirectory(disk, variables, own);

    config.processPaths(variables, std::filesystem::current_path());
    config.readConfiguration(variables, options.mDescription);
    startLogAndSettings(disk, config);

    // Before the verb, as `--help` is: a switch that answers instead of the command is one
    // the command never sees.
    if (variables["list-views"].as<bool>()) {
        return runListViews(disk);
    }

    const std::optional<Verb> chosen = verbNamed(command);
    if (!chosen.has_value()) {
        Startup::getRawStdout() << "Unknown command: " << command << "\n\n";
        printUsage(options.mDescription);
        return ExitStatus::Refused;
    }

    // Before the command runs: every option is declared on one description, so a command took every one and
    // read those it knew, and `shot --views=balmora` rendered the default view without a word.
    if (const std::string complaint = options.complainAbout(line, *chosen); !complaint.empty()) {
        Startup::getRawStdout() << complaint;
        return ExitStatus::Refused;
    }

    const MWRender::RtxBackend backend = backendFor(*chosen, MWRender::askedBackend());

    // **The line read once, into what each option means**, once the configuration filled
    // what it left: every verb reads this, and none looks an option up by its name.
    const ToolLine read = options.read(disk, variables, *chosen);

    // **Every verb on one kind of core unless the line says how many**, before any thread of the run starts. Eight
    // legs of `one-cell-walk` in turn: the walk's p99 read 1.75 to 1.85 ms in three of the four held to the
    // performance cores, and 2.42 to 2.96 ms in the four the system placed.
    if (read.mCpus.has_value()) {
        Log(Debug::Info) << "Kept to " << Platform::Process::keepToCpus(*read.mCpus) << " logical CPUs";
    } else if (const std::size_t kept = Platform::Process::keepToPerformanceCores(); kept > 0) {
        Log(Debug::Info) << "Kept to the " << kept << " logical CPUs of the performance cores";
    }
    // Once the run has the CPUs it is kept to, which are what its hands are counted by.
    Vitals::Board board(Crash::boardRoom());
    const Startup::LogCounting logCounting(board);
    std::optional<Common::DeedLog> deeds;
    if (!read.mBench.mTraces.empty()) {
        deeds.emplace(FrameTraces::sDeedsMost);
    }
    Threads::ThreadSystem threads(Platform::Process::usableCpuCount(), deeds.has_value() ? &*deeds : nullptr);
    const Vitals::Watch watch(
        threads, gameDisk, board, *chosen == Verb::Tour ? Vitals::Speaks::Never : Vitals::Speaks::InTheLog
    );

    // **Before any verb makes a device, because the driver reads where its cache is once.**
    // A cache of the shaders this run reads and of nothing else (`DriverCache`).
    const HarnessShaders shaders(disk, *chosen, read.mShaderSource, read.mShaders);
    const DriverCache driverCache(disk, harnessDirectory(), shaders.getName(), shaders.getSet().mDigest);
    driverCache.applyToDriver();
    driverCache.sweep();

    // Read once for the run, which every framed verb asks three or more of.
    const ShippedDefaults shipped(disk, config);
    return sCommands[static_cast<std::size_t>(*chosen)].mRun(
        Command{ .mThreads = threads,
            .mDisk = disk,
            .mGameDisk = gameDisk,
            .mBoard = board,
            .mLine = read,
            .mConfig = config,
            .mOwnDirectory = own,
            .mShaders = shaders.getSet(),
            .mShadersName = shaders.getName(),
            .mVerb = *chosen,
            .mBackend = backend,
            .mShipped = shipped }
    );
}

std::int32_t run(std::int32_t argc, char* argv[]) {
    // Failures are reported here rather than left to `Startup::wrapApplication`, which puts up
    // an SDL message box when stdin is not a terminal. This tool is meant to be usable over
    // ssh and from a script, where a dialog nobody can see is a hang.
    try {
        return codeOf(dispatch(argc, argv));
    } catch (const bpo::error& e) {
        Startup::getRawStderr() << "openmw-rtxtool: " << e.what() << '\n';
        return codeOf(ExitStatus::Refused);
    } catch (const LineRefused& e) {
        Startup::getRawStderr() << "openmw-rtxtool: " << e.what() << '\n';
        return codeOf(ExitStatus::Refused);
    } catch (const std::exception& e) {
        Startup::getRawStderr() << "openmw-rtxtool: " << e.what() << '\n';
        return codeOf(ExitStatus::Failed);
    }
}
} // namespace
} // namespace RtxTool

int main(std::int32_t argc, char* argv[]) {
    // **Huge pages for a verb whose row asks them (`VerbPolicy::mRestartsOnHugePages`), before anything else**,
    // since the process this starts keeps no thread and no state of this one.
    if (argc > 1) {
        if (const std::optional<RtxTool::Verb> verb = RtxTool::verbNamed(argv[1]);
            verb.has_value() && RtxTool::policyOf(*verb).mRestartsOnHugePages) {
            Platform::Process::restartOnHugePages(argv);
        }
    }

    // The catcher's box is off and the catcher is on: a dialog waiting for a click is a run that never finishes,
    // and a measured run that crashes or hangs should still leave the report a player's game would. Not
    // overwritten, so a shell can still ask for the box, or turn the catcher off.
    Platform::Process::setEnvironmentDefault("OPENMW_CRASH_DIALOG", "0");

    return Startup::wrapApplication(RtxTool::run, argc, argv, RtxTool::applicationName);
}
