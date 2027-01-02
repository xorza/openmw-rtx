#include "plans.hpp"

#include <algorithm>
#include <cassert>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <format>
#include <functional>
#include <optional>
#include <ostream>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <glm/vec2.hpp>

#include <apps/rtxtool/model/benchrun.hpp>
#include <apps/rtxtool/model/benchspec.hpp>
#include <apps/rtxtool/model/blockfile.hpp>
#include <apps/rtxtool/model/linerefused.hpp>
#include <apps/rtxtool/model/runidentity.hpp>
#include <apps/rtxtool/model/tour.hpp>
#include <apps/rtxtool/model/viewfile.hpp>
#include <apps/rtxtool/model/walk.hpp>
#include <components/files/conversion.hpp>
#include <components/measures/constants.hpp>
#include <components/rtx/frame/renderprofile.hpp>
#include <components/settings/values.hpp>
#include <components/startup/logging.hpp>
#include <components/upscaling/upscaling.hpp>
#include <components/version/version.hpp>

#include "harnessfolder.hpp"

namespace RtxTool {
namespace {
/// The sky the line names for every place it stages: `stopFor` is the rule it feeds.
PlaceSky skyGiven(const ToolLine::Sky& sky, const Framed& framed) {
    return PlaceSky{
        .mHour = sky.mHour,
        .mDay = framed.mDay,
        .mWeather = sky.mWeather,
        .mAir = sky.mAir,
    };
}

/// What `command` runs, but for the card, which only the renderer names.
RunIdentity identityOf(const Command& command) {
    std::string build = Version::getOpenmwVersionDescription();
    std::ranges::replace(build, '\n', ' ');
    return RunIdentity{ .mBuild = std::move(build),
        .mDevice = {},
        .mShaders = std::string(command.mShadersName),
        .mShadersDigest = command.mShaders.mDigest[0],
        .mCensus = command.mShaders.mCensus,
        .mContent = command.mLine.mGame.mContent };
}

/// Where someone starts when they have said nothing about where: the ship at Seyda Neen,
/// where the game starts and the one place every player of it has stood.
constexpr std::string_view sDefaultView = "seyda-neen-ship";

/// Whether a run starts from a savegame, which is then what says where the player stands
/// and what hour and weather it is — unless the line names a view or a cell over it.
bool startsFromSave(const ToolLine::Places& places) {
    return !places.mSave.empty();
}

/// The view a run names, or null where it named none and gave a cell instead.
const View* findChosenView(Disk::FileSystem& disk, const ToolLine::Places& places, std::vector<View>& views) {
    std::string name = places.mView;
    if (name.empty()) {
        if (!places.mCell.empty() || startsFromSave(places)) {
            return nullptr;
        }

        name = sDefaultView;
    }

    views = loadViews(disk, viewsFile());
    const View* const chosen = findView(views, name);
    if (chosen == nullptr) {
        throw LineRefused(describeUnknownView(name));
    }
    return chosen;
}

/// The views the line names (`chooseViews`), whose fault an unknown one is.
std::vector<View> viewsNamed(const std::vector<View>& views, const std::vector<std::string>& named) {
    Result<std::vector<View>, std::string> chosen = chooseViews(views, named);
    if (!chosen.isOk()) {
        throw LineRefused(chosen.error());
    }
    return std::move(chosen.value());
}

/// The views a suite names, whose file's fault an unknown one is.
std::vector<View> viewsOfSuite(const std::vector<View>& views, const std::vector<std::string>& named) {
    Result<std::vector<View>, std::string> chosen = chooseViews(views, named);
    if (!chosen.isOk()) {
        throw std::runtime_error(chosen.error());
    }
    return std::move(chosen.value());
}

/// Has `request` write its frames' hashes into `out` and read a reference's from `against`,
/// each where it is named.
void hashInto(SessionRequest& request, const std::filesystem::path& out, const std::filesystem::path& against) {
    if (!out.empty()) {
        std::get<Flies>(request.mPurpose).mFiles.mHashes = out / sRunHashes;
    }
    if (!against.empty()) {
        request.mAgainst = against / sRunHashes;
    }
}

/// What `policy` does to one place: the route and the track a command does not follow go, the clock stops
/// where the row freezes and nothing is flown, and every frame is hashed where the row hashes. A frozen world
/// makes what one frame differs from the next by the renderer alone, which is what a picture, a digest and a
/// pixel comparison are about; a view's route is flown with the clock going, because a camera crossing a
/// stopped world measures streaming. A route that holds the world is the command's own staging and is left.
void applyPolicy(const VerbPolicy& policy, Stop& stop) {
    Schedule& schedule = stop.mSchedule;
    const Route* const route = schedule.getRoute();
    const bool held = route != nullptr && route->mWorldHeld;
    const bool flown = route != nullptr && (policy.mFliesRoutes || held);
    const bool followed = schedule.getTrack() != nullptr && policy.mFollowsTracks;
    if (!flown && !followed) {
        schedule.mMotion = Stands{};
    }

    schedule.mFrozen = policy.mFreezes && (!flown || held);
    stop.mSchedule.mFreeCamera = policy.mPlayed;
    stop.mActions.mHash = stop.mActions.mHash || policy.mHashes;
}

/// How long every stop of a run lasts, from what the command line asked for.
BenchSpec specFrom(const ToolLine::Bench& line) {
    return BenchSpec{ .mRun = line.getSpan(), .mWarm = BenchSpan::seconds(line.mWarmup) };
}

/// The one place a command names on its line, as a stop: a view, a cell, a save, and
/// whatever the line says over them.
Stop stageOnePlace(const Command& command, const Framed& framed) {
    const ToolLine::Places& places = command.mLine.mPlaces;
    const ToolLine::Sky& sky = command.mLine.mSky;

    // Holds what the view below points into, for as long as this function needs it.
    std::vector<View> views;
    const View* found = findChosenView(command.mDisk, places, views);
    const CellAddress& cell = places.mCell;

    // A save is the place unless the line names one over it: the stop stands where the save left the player,
    // at its hour, day and weather, where `stopFor` would use a view's noon, clear sky and first day.
    Stop staged;
    if (found == nullptr && cell.empty() && startsFromSave(places)) {
        staged.mPlace.mName = Files::pathToUnicodeString(places.mSave.stem());
        staged.mPlace.mSky.mHour = sky.mHour;
        staged.mPlace.mSky.mWeather = sky.mWeather;
        staged.mPlace.mSky.mAir = sky.mAir;
        if (command.mLine.mFrame.mDay.mNamed) {
            staged.mPlace.mSky.mDay = framed.mDay;
        }
    } else {
        const View view = found != nullptr ? *found : View{ .mPlace = { .mStand = { .mCell = cell } } };
        staged = stopFor(view, skyGiven(sky, framed));
    }

    // Anything given on the command line wins over the view, which is the rule `stopFor`
    // already follows for the hour and the sky.
    if (places.mPos.has_value()) {
        staged.mPlace.mStand.mEye = places.mPos;
    }

    if (places.mLook.has_value() && !staged.mPlace.mStand.lookAt(*places.mLook)) {
        throw LineRefused("--look faces the camera from an eye, and neither --pos nor the view names one");
    }

    return staged;
}

/// The places a picture or a report is made at, each held still: the views `--views` names, or the one place
/// the line names where it names none. Held still here and not by each command, so a picture the world moved
/// under cannot come out of a command that forgot the freeze.
///
/// @param frames how many to measure at each place once the world has arrived.
std::vector<Stop> stagePlaces(const Command& command, const Framed& framed, const std::uint32_t frames) {
    const std::optional<std::vector<std::string>>& named = command.mLine.mPlaces.mViews;

    // A place named beside `--views` was refused as the line was read (`ToolOptions::read`).
    std::vector<Stop> stops;
    if (!named.has_value()) {
        stops.push_back(stageOnePlace(command, framed));
    } else {
        stops = stopsFrom(viewsNamed(loadViews(command.mDisk, viewsFile()), *named), command.mLine, framed);
    }

    for (Stop& stop : stops) {
        measureFrames(stop, frames);
    }

    return stops;
}
} // namespace

std::vector<Stop> stopsFrom(const std::vector<View>& views, const ToolLine& line, const Framed& framed) {
    const PlaceSky given = skyGiven(line.mSky, framed);

    std::vector<Stop> stops;
    stops.reserve(views.size());
    for (const View& view : views) {
        stops.push_back(stopFor(view, given));
    }

    return stops;
}

std::filesystem::path outOf(const Command& command) {
    return command.mLine.mOut.value_or(std::filesystem::path(verbName(command.mVerb)));
}

MWRender::RtxBackend backendFor(const Verb verb, const MWRender::RtxBackend asked) {
    switch (policyOf(verb).mPicture) {
        case VerbPicture::Never:
            return MWRender::RtxBackend::Null;
        case VerbPicture::Spared:
            return asked;
        case VerbPicture::Needed:
            break;
    }
    if (asked == MWRender::RtxBackend::Null) {
        throw LineRefused(
            "`" + std::string(verbName(verb))
            + "` needs a picture, and OPENMW_RTX_BACKEND names the backend that draws none"
        );
    }
    return asked;
}

HostedRun sessionFor(const Command& command, Framed framed, std::vector<Stop> stops) {
    const ToolLine::Session& line = command.mLine.mSession;

    const VerbPolicy& policy = policyOf(command.mVerb);
    for (Stop& stop : stops) {
        applyPolicy(policy, stop);
    }

    HostedRun hosted{ .mWindow = framed.mWindow, .mRequest = {}, .mAsks = framed.mAsks };
    SessionRequest& request = hosted.mRequest;
    request.mStops = std::move(stops);
    request.mSetup = std::move(framed.mSetup);
    if (command.mBackend == MWRender::RtxBackend::Null) {
        request.mSetup.drawNothing();
        if (std::ranges::any_of(request.mStops, [](const Stop& stop) { return stop.mActions.mHash; })) {
            throw LineRefused("frames are hashed for --out and --against, and the null backend draws none");
        }
    }
    // A tour's stops are planned once the world stands, and hash as the verb does.
    request.mSetup.mMirror.mDigests = policy.mHashes || std::ranges::any_of(request.mStops, [](const Stop& stop) {
        return stop.mActions.mHash || stop.mActions.mDigest;
    });
    // The frame at the window's size, so the frame is shown pixel for pixel.
    request.mSetup.mWindowPixels = glm::ivec2(
        static_cast<std::int32_t>(framed.mWindow.mWidth), static_cast<std::int32_t>(framed.mWindow.mHeight)
    );
    request.mStep = framed.mStep;
    request.mPlayed = policy.mPlayed;
    request.mKeptFrames = outOf(command);
    request.mUse = policy.mUse;
    request.mIdentity = identityOf(command);
    request.mHud = line.mHud;
    request.mSpellHands = line.mSpellHands;
    request.mSetup.mInterface = request.mPlayed || request.mHud;
    request.mSetup.mStandsAtChange = policy.mStandsAtChange;
    request.mVanity = line.mVanity;
    request.mNightEye = line.mNightEye;
    request.mRandomSeed = line.mRandomSeed;

    return hosted;
}

SuiteRun chooseBenchViews(
    Disk::FileSystem& disk,
    const ToolLine& line,
    const std::string_view ownSuite,
    Framed& framed
) {
    const ToolLine::Places& places = line.mPlaces;
    const std::vector<View> views = loadViews(disk, viewsFile());

    SuiteRun run;
    std::vector<std::string> wanted;
    if (!places.mViews.has_value()) {
        run.mSuite = places.mSuite.value_or(std::string(ownSuite));

        const std::vector<BenchSuite> suites = loadSuites(disk, suitesFile());
        const BenchSuite* suite = findSuite(suites, run.mSuite);
        if (suite == nullptr) {
            std::string known;
            for (const BenchSuite& candidate : suites) {
                known += "\n  " + candidate.mName + "   " + candidate.mNote;
            }

            throw LineRefused("no suite is called \"" + run.mSuite + "\". These are:" + known);
        }

        wanted = suite->mViews;
        if (suite->mSettled.has_value()) {
            framed.mSetup.mSettled = suite->mSettled;
        }
        if (suite->mReach.has_value() && !line.mFrame.mDistantCells.has_value()) {
            framed.mSetup.mMirror.mReach.mCells = *suite->mReach;
        }
    } else {
        wanted = *places.mViews;
    }

    run.mViews = places.mViews.has_value() ? viewsNamed(views, wanted) : viewsOfSuite(views, wanted);
    return run;
}

HostedRun planScene(const Command& command, Framed framed) {

    std::vector<Stop> stops = stagePlaces(command, framed, 1);
    for (Stop& stop : stops) {
        stop.mActions.mFind = command.mLine.mFind;
        stop.mActions.mDigest = stop.mActions.mFind.empty();
        stop.mActions.mWalkTwice = true;
    }

    return sessionFor(command, std::move(framed), std::move(stops));
}

ShotPlan planShot(const Command& command, Framed framed) {
    const ToolLine::Shot& line = command.mLine.mShot;

    // Traced more than once, because one submit measures the clock and not the shader: a GPU idles at a
    // fraction of its clock and ramps only under load. An accumulated picture's count is its own, which no line
    // names beside a repeat (`ToolOptions::read`).
    const std::uint32_t accumulate = line.mAccumulate;
    const std::uint32_t frames = accumulate > 0 ? accumulate : std::max(line.mRepeat, 1u);

    std::vector<Stop> stops = stagePlaces(command, framed, frames);

    ShotPlan plan;
    plan.mOut = outOf(command);

    // **What each picture is held to is where it came from.** A frame the wavelet composed and nothing
    // upscaled is the picture the hashes cannot judge; a doll and a tile are always denoised
    // (`Reconstruction::forPicture`).
    const Rtx::RenderProfile& profile = framed.mSetup.mRun.mProfile;
    const PictureRule frameRule = profile.mReconstruction.mDenoise && !Upscaling::upscales(profile.mUpscale)
        ? PictureRule::Denoised
        : PictureRule::Hashed;

    const std::string& doll = line.mDoll;
    for (Stop& stop : stops) {
        stop.mSchedule.mAccumulate = accumulate;

        const auto file = [&](const std::string_view suffix, const PictureRule rule) {
            plan.mPictures.push_back(
                ShotPlan::Asked{ .mStop = stop.mPlace.mName,
                    .mPicture
                    = WrittenPicture{ .mFile = stop.mPlace.mName + std::string(suffix) + ".png", .mRule = rule } }
            );
            return plan.mOut / plan.mPictures.back().mPicture.mFile;
        };

        stop.mActions.mCapture = Actions::Capture{ .mFile = file("", frameRule), .mOf = Actions::Capture::Of::Shown };
        if (!doll.empty()) {
            stop.mActions.mDoll = Actions::Doll{ .mWho = doll, .mFile = file("-doll", PictureRule::Denoised) };
        }
        if (line.mMap) {
            stop.mActions.mMapTile = file("-map", PictureRule::Denoised);
        }
    }

    plan.mRun = sessionFor(command, std::move(framed), std::move(stops));
    plan.mRun.mFolders = { plan.mOut };
    hashInto(plan.mRun.mRequest, plan.mOut, command.mLine.mAgainst);
    return plan;
}

std::vector<WrittenPicture> picturesStood(
    const std::span<const ShotPlan::Asked> asked,
    const std::span<const std::string> passedOver
) {
    std::vector<WrittenPicture> stood;
    stood.reserve(asked.size());
    for (const ShotPlan::Asked& picture : asked) {
        if (std::ranges::find(passedOver, picture.mStop) == passedOver.end()) {
            stood.push_back(picture.mPicture);
        }
    }
    return stood;
}

HostedRun planBench(const Command& command, Framed framed) {
    const ToolLine::Bench& line = command.mLine.mBench;

    framed.mSetup.mHeadless = !line.mWindow;
    framed.mSetup.mRun.mZoneCounters = line.mCounters;

    const SuiteRun run = chooseBenchViews(command.mDisk, command.mLine, "default", framed);
    std::vector<Stop> stops = stopsFrom(run.mViews, command.mLine, framed);

    const BenchSpec spec = specFrom(line);
    const std::vector<Sky::Weather>& turn = command.mLine.mSky.mTurn;
    // **Nothing written and nothing hashed unless asked**: a bench measures, and a frame read back waits on the
    // device. `--out` is where its hashes go, and its pictures where asked.
    const std::filesystem::path out = command.mLine.mOut.value_or(std::filesystem::path());
    const std::filesystem::path& against = command.mLine.mAgainst;
    if (line.mPictures && out.empty()) {
        throw LineRefused("--pictures writes into --out, and no --out was named");
    }
    const bool hashing = !out.empty() || !against.empty();

    const std::filesystem::path& frameTimes = line.mFrameTimes;
    for (Stop& stop : stops) {
        stop.mSchedule.mSpec = spec;
        stop.mSchedule.mTurnThrough = turn;
        stop.mActions.mHash = hashing;
        if (!frameTimes.empty()) {
            stop.mActions.mFrameTimes = frameTimes / (stop.mPlace.mName + ".txt");
        }
    }

    HostedRun hosted = sessionFor(command, std::move(framed), std::move(stops));
    SessionRequest& request = hosted.mRequest;
    request.mSuite = run.mSuite;
    std::get<Flies>(request.mPurpose).mFiles.mJson = line.mJson;
    hashInto(request, out, against);
    if (line.mPictures) {
        request.mPictures = out;
    }
    request.mTraces = line.mTraces;
    for (const std::filesystem::path& folder : { out, frameTimes, line.mTraces }) {
        if (!folder.empty()) {
            hosted.mFolders.push_back(folder);
        }
    }
    request.mPerfControl = line.mPerfControl;
    return hosted;
}

HostedRun planView(const Command& command, Framed framed) {

    // On the wall, because somebody is watching: a stepped world runs as fast as the card draws it, three times
    // over at two hundred frames a second, and the played game follows the wall.
    framed.mSetup.mHeadless = false;
    framed.mStep = std::nullopt;

    Stop staged = stageOnePlace(command, framed);

    // **A schedule with no end, because somebody is watching.** `--frames` closes it after that many, which is
    // how the window path gets exercised by something that cannot click.
    const std::uint32_t frames = command.mLine.mBench.mFrames;
    staged.mSchedule.mSpec.mRun = frames > 0 ? BenchSpan::frames(frames) : BenchSpan::untilClosed();

    std::vector<Stop> stops;
    stops.push_back(std::move(staged));

    HostedRun hosted = sessionFor(command, std::move(framed), std::move(stops));
    SessionRequest& request = hosted.mRequest;
    std::get<Flies>(request.mPurpose).mQuitAtEnd = frames > 0;
    request.mKeys = command.mLine.mKeys;
    request.mHomePictures = outOf(command);
    return hosted;
}

HostedRun planCheck(const Command& command, Framed framed) {
    if (!command.mLine.mFrame.mHold.mNamed) {
        framed.mSetup.mRun.mProfile.mStressOverlapMs = sCheckHoldMs;
    }

    const SuiteRun run = chooseBenchViews(command.mDisk, command.mLine, "check", framed);
    std::vector<Stop> stops = stopsFrom(run.mViews, command.mLine, framed);

    // Every picture a stop can write, at the first place, because each leaves through a path the frame's own
    // passes never touch: the capture's read back, and the tile's and the doll's offscreen traces with targets
    // of their own. Under the layers, this is what finds a barrier they miss.
    const std::filesystem::path out = outOf(command);
    Stop& first = stops.front();
    first.mActions.mCapture = Actions::Capture{ .mFile = out / (first.mPlace.mName + ".png") };
    first.mActions.mMapTile = out / (first.mPlace.mName + "-map.png");
    first.mActions.mDoll = Actions::Doll{ .mWho = "fargoth", .mFile = out / (first.mPlace.mName + "-doll.png") };

    const std::span<const Check> every = everyCheck();
    for (Stop& stop : stops) {
        measureFrames(stop);

        for (const Check check : every) {
            if (canAsk(check, stop, framed.mSetup)) {
                stop.mActions.mChecks.push_back(check);
            }
        }

        // A route runs for as long as the line says, and ends where it arrives.
        if (stop.mSchedule.getRoute() != nullptr) {
            stop.mSchedule.mSpec.mRun = BenchSpan::seconds(command.mLine.mBench.mSeconds);
        }
    }

    HostedRun hosted = sessionFor(command, std::move(framed), std::move(stops));
    hosted.mRequest.mSuite = run.mSuite;
    hosted.mFolders = { out };
    return hosted;
}

NoiseRun planNoiseRun(const Command& command, Framed framed) {
    const ToolLine::Noise& line = command.mLine.mNoise;

    const SuiteRun suite = chooseBenchViews(command.mDisk, command.mLine, "noise", framed);
    const Rtx::ReconstructionRequest played = framed.mSetup.mRun.mProfile.mReconstruction;

    NoiseRun run{ .mRun = {},
        .mPlan = planNoise(
            NoiseAsk{
                .mPlaces = stopsFrom(suite.mViews, command.mLine, framed),
                .mFolder = outOf(command),
                .mPlayed = played,
                .mVersus = line.mVersus,
                .mStrafe = line.mStrafe,
                .mWalk = line.mWalk,
                .mCut = line.mCut,
                .mStep = worldStep(framed.mStep),
            }
        ),
        .mFolder = outOf(command) };

    // **The renderer's count the most either side traces**, which its targets are made for
    // (`Renderer::setBounceRays`): every stop names its side's own (`planNoise`).
    framed.mSetup.mRun.mProfile.mReconstruction.mSampling.mBounceRays = std::max(
        played.mSampling.mBounceRays,
        line.mVersus.has_value() ? line.mVersus->mSampling.mBounceRays : played.mSampling.mBounceRays
    );

    run.mRun = sessionFor(command, std::move(framed), run.mPlan.mStops);
    run.mRun.mRequest.mSuite = suite.mSuite;
    run.mRun.mRequest.mKeepsPictures = true;
    run.mRun.mFolders = { run.mFolder };
    return run;
}

FilmRun planFilmRun(const Command& command, Framed framed) {
    const std::filesystem::path& keys = command.mLine.mKeys;
    if (keys.empty()) {
        throw LineRefused("a film needs --keys=<file>, the keys `view --keys` appends on Home");
    }

    // **The step is the run's, and the film counts every length in it**: the world moves a
    // frame of film between two frames.
    FilmPacing pacing = command.mLine.mFilm.mPacing;
    framed.mStep = pacing.mStep;
    framed.mSetup.mSettled = true;
    if (framed.mSetup.mRun.mProfile.mUpscaler == Upscaling::UpscalerChoice::Off) {
        throw LineRefused("a film is made under an upscaler, at native: name --upscaler=fsr or dlss");
    }
    framed.mSetup.mRun.mProfile.mUpscale = sFilmUpscale;

    pacing.mFieldOfView = framed.mWindow.mFieldOfView;
    pacing.mAspect = static_cast<float>(framed.mWindow.mWidth) / static_cast<float>(framed.mWindow.mHeight);
    pacing.mDay = framed.mDay;
    pacing.mTurn = command.mLine.mSky.mTurn;

    FilmRun run{
        .mRun = {}, .mPlan = planFilm(loadKeys(command.mDisk, keys), pacing), .mFrames = outOf(command) / "frames"
    };
    run.mRun = sessionFor(command, std::move(framed), stopsFor(run.mPlan, run.mFrames));
    run.mRun.mFolders = { run.mFrames };
    return run;
}

HostedRun planTourRun(const Command& command, Framed framed, std::function<WorldMap()> readMap) {
    const ToolLine::Tour& line = command.mLine.mTour;
    TourPacing pacing = line.mPacing;
    framed.mStep = pacing.mStep;
    pacing.mDay = framed.mDay;
    pacing.mGridRadius = Constants::CellGridRadius;

    // The rooms a person named as mattering, the interiors of the suite that measures them.
    const std::vector<BenchSuite> suites = loadSuites(command.mDisk, suitesFile());
    if (const BenchSuite* interiors = findSuite(suites, "interiors")) {
        for (const View& view : viewsOfSuite(loadViews(command.mDisk, viewsFile()), interiors->mViews)) {
            if (const CellAddress& cell = view.mPlace.mStand.mCell; !cell.empty() && !cell.isExterior()) {
                pacing.mNamedRooms.push_back(cell.getSpelling());
            }
        }
    }

    framed.mSetup.mHeadless = !command.mLine.mBench.mWindow;
    // **Unsettled, as the game streams**: a stated step settles a run, whose every hand-over then pours all it
    // has into one frame and waits for each texel and block asked (`MWRender::RunSetup::mSettled`). A tour
    // states its step for its pace alone, and no other run compares its frames: settled, a hand-over stood 59
    // to 186 ms on the handheld's dense legs, where the game's shares hold one to 18 to 31
    // (`.notes/research/2026-12-02-a-tour-flown-settled.md`).
    framed.mSetup.mSettled = false;
    // **The game's own expiry**, as a tour's memory is a figure it reports, and no other run compares its frames.
    framed.mSetup.mSteppedExpiry = MWRender::SteppedExpiry::AsTheGame;
    // The rate the step was made from and not one over the step, which rounds to 59.9999962.
    assert(pacing.mStep == sStepSeconds && "a tour steps at the measured rate, which its limit is held to");
    if (line.mPaced) {
        framed.mWindow.mFramerateLimit = sStepRate;
    }

    // What the tour writes, each after every leg: its record and its findings, the pictures Home marks, and each
    // leg's frames where asked.
    const std::filesystem::path out = outOf(command);
    const std::filesystem::path frameTimes = command.mLine.mBench.mFrameTimes;

    HostedRun hosted = sessionFor(command, std::move(framed), {});
    // **The game as a player plays it** wherever a tour can be: its streaming at the flight's pace, its threaded
    // physics, and its interface over the frame.
    hosted.mPreload = preloadFlownAt(command.mThreads, command.mShipped, pacing.mSpeed);
    hosted.mPhysicsThreads = command.mShipped.get(Settings::physics().mAsyncNumThreads);
    SessionRequest& request = hosted.mRequest;
    request.mHud = true;
    request.mSetup.mInterface = true;
    request.mWhenAStopFails = WhenAStopFails::GoesOn;
    // **A plan states no path**: it flies nothing, so the last tour's record, findings and marks stand as they
    // were, and no folder is made for it.
    if (line.mPlan) {
        request.mPurpose = PlansOnly{};
    } else {
        hosted.mFolders = { out };
        request.mTraces = command.mLine.mBench.mTraces;
        for (const std::filesystem::path& folder : { frameTimes, request.mTraces }) {
            if (!folder.empty()) {
                hosted.mFolders.push_back(folder);
            }
        }
        request.mPurpose = Flies{ .mFiles = { .mJson = out / "tour.jsonl", .mHashes = {} } };
        request.mWatching = SessionRequest::Watching{ .mFailOn = line.mFailOn,
            .mPaced = line.mPaced,
            .mFindings = out / "findings.txt",
            .mExpected = line.mExpected };
        request.mHomePictures = out / "marks";
    }
    request.mPlanWhereTheWorldStands = [pacing, line, setup = request.mSetup, frameTimes, readMap = std::move(readMap),
                                           policy = policyOf(command.mVerb)](const float ownTimeScale) mutable {
        pacing.mTimeScale = ownTimeScale;
        const auto reading = std::chrono::steady_clock::now();
        const WorldMap map = readMap();
        const std::chrono::duration<double> read = std::chrono::steady_clock::now() - reading;
        const TourPlan plan = planTour(map, pacing);
        const Result<std::vector<std::size_t>, std::string> legs = line.mLegs.pick(plan);
        if (!legs.isOk()) {
            throw LineRefused(legs.error());
        }
        Startup::getRawStdout() << describePlan(plan, legs.value(), line.mFrameMs)
                                << std::format("  the content's map read in {:.2f} s\n", read.count()) << std::flush;
        if (line.mPlan) {
            return std::vector<Stop>{};
        }

        // Every claim a leg can answer, asked at its end.
        std::vector<Stop> stops = stopsFor(plan, legs.value());
        for (Stop& stop : stops) {
            applyPolicy(policy, stop);
            for (const Check check : everyCheck()) {
                if (canAsk(check, stop, setup)) {
                    stop.mActions.mChecks.push_back(check);
                }
            }
            // A leg's name is the cell's spelling, which a file name may not hold.
            if (!frameTimes.empty()) {
                stop.mActions.mFrameTimes = frameTimes / (stopNameOf(stop.mPlace.mName) + ".txt");
            }
        }
        return stops;
    };
    return hosted;
}

NavPlan planNav(const Command& command, Framed framed) {
    assert(command.mLine.mNav.mMode != NavMode::Join && "records are joined in no game");

    // The world the navigator stands in and no more: no distance, and nothing waited for but the cells.
    framed.mSetup.mMirror.mReach.mCells = 0.0f;
    framed.mSetup.mSettled = false;

    NavPlan plan{ .mRun = {},
        .mAsk = { .mMode = command.mLine.mNav.mMode,
            .mEvery = command.mLine.mNav.mEvery,
            .mStore = outOf(command) / "navmesh-store",
            .mOnly = command.mLine.mPlaces.mCell,
            .mPart = command.mLine.mNav.mPart.value_or(NavPart{}),
            .mBegun = command.mLine.mNav.mPart.has_value() ? outOf(command) / "begun" : std::filesystem::path(),
            .mList = readWalks(BlockFile::load(command.mDisk, walksFile())) },
        .mOut = outOf(command) };
    plan.mRun = sessionFor(command, std::move(framed), {});
    plan.mRun.mFolders = { plan.mOut };
    return plan;
}
} // namespace RtxTool
