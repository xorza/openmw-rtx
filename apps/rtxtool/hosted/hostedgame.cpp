#include "hostedgame.hpp"

#include <filesystem>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

#include <apps/rtxtool/line/harnessfolder.hpp>
#include <apps/rtxtool/line/runfolder.hpp>
#include <apps/rtxtool/line/toolline.hpp>
#include <apps/rtxtool/model/benchrun.hpp>
#include <components/debug/debugging.hpp>
#include <components/fallback/fallback.hpp>
#include <components/fallback/validate.hpp>
#include <components/files/configurationmanager.hpp>
#include <components/files/multidircollection.hpp>
#include <components/platform/process.hpp>
#include <components/settings/values.hpp>
#include <components/toutf8/toutf8.hpp>

namespace RtxTool {
namespace {
/// Everything a hosted run writes into the settings before the engine reads them: the
/// window it is presented in, and the cells' preloading and the physics' threads where the run asks for the
/// game's own.
///
/// These are settings and not a second command line, because both binaries have to reach one engine
/// configured one way. What the trace and the mirror are configured by travels in the `RunSetup`
/// (`SessionRequest::mSetup`) and never through the registry, which is the player's. **The one place a
/// hosted run writes the registry.**
void applyHostedSettings(const HostedRun& run) {
    run.mWindow.writeSettings();
    Settings::groundcover().mEnabled.set(run.mAsks.mGroundcover);
    if (const std::optional<HostAsks::MenuBounces>& bounces = run.mAsks.mMenuBounces) {
        Settings::rtx().mIndirectLighting.set(bounces->mIndirectLighting);
        Settings::rtx().mBounceRays.set(bounces->mBounceRays);
    }
    if (run.mPreload.has_value()) {
        run.mPreload->writeSettings();
    }

    // Physics on the frame's own thread, so a run is the same run twice: a physics worker refreshes the
    // AI's line-of-sight cache after each step (`PhysicsTaskScheduler::refreshLOSCache`) while the AI
    // reads it, and whether a refresh landed before a read is the worker's timing, which sends an actor
    // that saw or did not see its target elsewhere.
    Settings::physics().mAsyncNumThreads.set(run.mPhysicsThreads.value_or(0));
}

/// **The shipped file's names for the content's companion maps**, which
/// `MWRender::Renderer::prepareResources` reads from the registry: two machines that differ
/// only in their `settings.cfg` then bench one scene. Whether to look for the maps is not
/// the registry's under the ray tracer (`RtxRenderer::setAutoMaps`).
void applyShippedMapNames(const ShippedDefaults& shipped) {
    Settings::ShadersCategory& shaders = Settings::shaders();
    shaders.mNormalMapPattern.set(shipped.get(shaders.mNormalMapPattern));
    shaders.mNormalHeightMapPattern.set(shipped.get(shaders.mNormalHeightMapPattern));
    shaders.mSpecularMapPattern.set(shipped.get(shaders.mSpecularMapPattern));
}

/// What the line asks of the process itself. Throws where the system would not take the process off huge
/// pages it was asked to run without.
void askOfProcess(const HostAsks& asks) {
    if (asks.mHugePages == TransparentHugePages::Off && !Platform::Process::refuseTransparentHugePages()) {
        throw std::runtime_error("--transparent-huge-pages=off: the system would not take the process off them");
    }
    if (asks.mHangLimit.has_value()) {
        Crash::setHangLimit(*asks.mHangLimit);
    }
}
} // namespace

void prepareHost(const Command& command, HostedRun& run) {
    if (command.mLine.mGame.mContent.empty()) {
        throw std::runtime_error(
            "no content file given: name one with --content, or point openmw.cfg at an installation"
        );
    }

    askOfProcess(run.mAsks);
    applyHostedSettings(run);
    for (const std::filesystem::path& folder : run.mFolders) {
        std::filesystem::create_directories(folder);
    }
    run.mRequest.mSaves = ownSavesFolder(command.mOwnDirectory);
    run.mRequest.mStores = findStoresFolder(command.mLine.mFrame.mContentCache, command.mConfig.getCachePath());
    if (!run.mRequest.mPlayed) {
        applyShippedMapNames(command.mShipped);
    }
}

HostedGame::HostedGame(const Command& command, const SessionRequest& run)
    : mEngine(command.mConfig) {
    const ToolLine& line = command.mLine;
    const ToolLine::Game& game = line.mGame;

    mEngine.setRecastMaxLogLevel(Debug::getRecastMaxLogLevel());

    mEngine.setEncoding(ToUTF8::calculateEncoding(game.mEncoding));
    mEngine.setResourceDir(line.mResources);

    Files::PathContainer dataDirs = game.mData;
    if (!game.mDataLocal.empty()) {
        dataDirs.push_back(game.mDataLocal);
    }

    // The keys exist where somebody plays the run (`VerbPolicy::mPlayed`), not wherever there is a
    // window: a bench shows one, and a key pressed there moved the clock, hour or weather under a
    // measurement that recorded none of it. A played run answers the brackets, comma, full stop, slash
    // and page keys with the weather and the clock through Lua scripts under the harness's own data
    // directory, Home and End through the session; the played game names neither.
    if (run.mPlayed) {
        dataDirs.push_back(keysDirectory());
    }

    mEngine.setDataDirs(std::move(dataDirs));

    for (const std::string& archive : game.mFallbackArchives) {
        mEngine.addArchive(archive);
    }

    // **The same first file and the same refusal of a repeat as `apps/openmw/main.cpp`.** A
    // content list read here and there by different rules is two installations described as
    // one, which is the drift this whole path exists to remove. A copy, and named as one:
    // the rule lives in an upstream file this fork does not edit.
    mEngine.addContentFile("builtin.omwscripts");
    if (run.mPlayed) {
        mEngine.addContentFile("rtxtool.omwscripts");
    }
    std::set<std::string_view> once{ "builtin.omwscripts" };
    for (const std::string& file : game.mContent) {
        if (!once.insert(file).second) {
            throw std::runtime_error("content file specified more than once: " + file);
        }

        mEngine.addContentFile(file);
    }

    for (const std::string& file : game.mGroundcover) {
        mEngine.addGroundcoverFile(file);
    }

    Fallback::Map::init(game.mFallback.mMap);

    // **Straight into the world, with no character generation.** `setSkipMenu(true, false)`
    // reaches `StateManager::newGame(true)`, which is the bypass a session wants: a stop says
    // where it stands, and standing anywhere at all is the only thing the start has to do.
    mEngine.setSkipMenu(true, false);
    mEngine.setSaveGameFile(line.mPlaces.mSave.u8string());
    mEngine.setRandomSeed(run.mRandomSeed);

    // No sound, and no mouse where nobody plays: an open audio device measures the mixer too, and a
    // grabbed pointer in an unplayed run has to be got back. A played one looks around as the game does,
    // as ungrabbed it went without relative mode and turned the camera by warps, which Wayland lets no
    // window make.
    mEngine.setSoundUsage(false);
    mEngine.setGrabMouse(run.mPlayed);
}

void HostedGame::go(OMW::EngineHost& host) {
    mEngine.setHost(host);
    mEngine.go();
}
} // namespace RtxTool
