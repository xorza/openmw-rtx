#include "engine.hpp"

#include <array>
#include <cassert>
#include <chrono>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <format>
#include <functional>
#include <memory>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>

#include <SDL3/SDL_error.h>
#include <SDL3/SDL_hints.h>
#include <SDL3/SDL_init.h>
#include <SDL3/SDL_version.h>
#include <SDL3/SDL_video.h>
#include <osg/Stats>
#include <osg/Timer>
#include <osg/Version>
#include <osg/ref_ptr>
#include <osgDB/ReaderWriter>
#include <osgDB/Registry>

#include <apps/openmw/mwbase/statemanager.hpp>
#include <apps/openmw/mwbase/windowmanager.hpp>
#include <apps/openmw/mwclass/classes.hpp>
#include <apps/openmw/mwdialogue/dialoguemanagerimp.hpp>
#include <apps/openmw/mwdialogue/journalimp.hpp>
#include <apps/openmw/mwdialogue/scripttest.hpp>
#include <apps/openmw/mwgui/mode.hpp>
#include <apps/openmw/mwgui/windowmanagerimp.hpp>
#include <apps/openmw/mwinput/inputmanagerimp.hpp>
#include <apps/openmw/mwinput/rendererkeys.hpp>
#include <apps/openmw/mwlua/luamanagerimp.hpp>
#include <apps/openmw/mwlua/worker.hpp>
#include <apps/openmw/mwmechanics/mechanicsmanagerimp.hpp>
#include <apps/openmw/mwrender/renderer.hpp>
#include <apps/openmw/mwrender/renderingmanager.hpp>
#include <apps/openmw/mwscript/compilercontext.hpp>
#include <apps/openmw/mwscript/interpretercontext.hpp>
#include <apps/openmw/mwscript/scriptmanagerimp.hpp>
#include <apps/openmw/mwsound/constants.hpp>
#include <apps/openmw/mwsound/soundmanagerimp.hpp>
#include <apps/openmw/mwstate/statemanagerimp.hpp>
#include <apps/openmw/mwworld/class.hpp>
#include <apps/openmw/mwworld/contentread.hpp>
#include <apps/openmw/mwworld/datetimemanager.hpp>
#include <apps/openmw/mwworld/localscripts.hpp>
#include <apps/openmw/mwworld/store.hpp>
#include <apps/openmw/mwworld/worldimp.hpp>
#include <components/bsa/registerarchives.hpp>
#include <components/common/language/result.hpp>
#include <components/common/random/rng.hpp>
#include <components/common/text/algorithm.hpp>
#include <components/common/vitals/threadvitals.hpp>
#include <components/compiler/extensions0.hpp>
#include <components/debug/debuglog.hpp>
#include <components/debug/framestats.hpp>
#include <components/disk/filesystem.hpp>
#include <components/esm/stringrefid.hpp>
#include <components/esm3/loadgmst.hpp>
#include <components/esm3/variant.hpp>
#include <components/files/configurationmanager.hpp>
#include <components/files/multidircollection.hpp>
#include <components/l10n/manager.hpp>
#include <components/l10n/messagebundles.hpp>
#include <components/loadinglistener/loadinglistener.hpp>
#include <components/platform/wholefile.hpp>
#include <components/resource/resourcesystem.hpp>
#include <components/resource/scenemanager.hpp>
#include <components/sceneutil/screencapture.hpp>
#include <components/sceneutil/unrefqueue.hpp>
#include <components/sceneutil/workqueue.hpp>
#include <components/sdlutil/imagetosurface.hpp>
#include <components/sdlutil/sdlinputwrapper.hpp>
#include <components/settings/settings.hpp>
#include <components/settings/shadermanager.hpp>
#include <components/settings/values.hpp>
#include <components/toutf8/toutf8.hpp>
#include <components/version/version.hpp>
#include <components/vfs/manager.hpp>

#include "profile.hpp"
#include "stagefigures.hpp"

namespace {
struct ScreenCaptureMessageBox {
    void operator()(const std::string& filePath) const {
        if (filePath.empty()) {
            MWBase::Environment::get().getWindowManager()->scheduleMessageBox(
                "#{OMWEngine:ScreenshotFailed}", MWGui::ShowInDialogueMode_Never
            );

            return;
        }

        auto l10n = MWBase::Environment::get().getL10nManager()->getContext("OMWEngine");
        std::string message = l10n->formatMessage("ScreenshotMade", { "file" }, { L10n::toUnicode(filePath) });

        MWBase::Environment::get().getWindowManager()->scheduleMessageBox(
            std::move(message), MWGui::ShowInDialogueMode_Never
        );
    }
};

struct IgnoreString {
    void operator()(const std::string&) const {}
};
} // namespace

void OMW::Engine::executeLocalScripts() {
    MWWorld::LocalScripts& localScripts = mWorld->getLocalScripts();

    localScripts.startIteration();
    std::pair<ESM::RefId, MWWorld::Ptr> script;
    while (localScripts.getNext(script)) {
        MWScript::InterpreterContext interpreterContext(&script.second.getRefData().getLocals(), script.second);
        mScriptManager->run(script.first, interpreterContext);
    }
}

bool OMW::Engine::frame(std::uint32_t frameNumber, float frametime) {
    const osg::Timer* const timer = osg::Timer::instance();
    // Stats times are relative to the renderer's start tick, so express it on the clock the subsystems use
    const Debug::FrameClock::time_point statsEpoch = Debug::FrameClock::now()
        - std::chrono::duration_cast<Debug::FrameClock::duration>(
            std::chrono::duration<double>(timer->delta_s(mRenderer->getStartTick(), timer->tick()))
        );
    osg::Stats* const stats = &mRenderer->getStats();
    Debug::FrameStats& frameStats = *mFrameStats;

    mEnvironment.setFrameDuration(frametime);

    try {
        // Stop the background GC started at the previous frame's end.
        // Input handling can run Lua (the menu key does), so the state
        // must not be collected from this point on.
        mLuaWorker->finishGc();

        // update input
        {
            ScopedProfile<UserStatsType::Input> profile(statsEpoch, frameNumber, frameStats);
            mInputManager->update(frametime, false);
        }

        // When the window is minimized, pause the game. Currently this *has* to be here to work around a MyGUI bug.
        // If we are not currently rendering, then RenderItems will not be reused resulting in a memory leak upon
        // changing widget textures (fixed in MyGUI 3.3.2), and destroyed widgets will not be deleted (not fixed yet,
        // https://github.com/MyGUI/mygui/issues/21)
        {
            ScopedProfile<UserStatsType::Sound> profile(statsEpoch, frameNumber, frameStats);

            if (!mWindowManager->isWindowVisible()) {
                mSoundManager->pausePlayback();
                return false;
            }
            mSoundManager->resumePlayback();

            // sound
            if (mUseSound) {
                mSoundManager->update(frametime);
            }
        }

        {
            ScopedProfile<UserStatsType::LuaSyncUpdate> profile(statsEpoch, frameNumber, frameStats);
            // Should be called after input manager update and before any change to the game world.
            // It applies to the game world queued changes from the previous frame.
            mLuaManager->synchronizedUpdate();
        }

        // What the scripts asked for is done and nothing else of the frame has begun, so nobody has an object of a cell
        // that is not held in hand, but for a window that shows one.
        if (!mWindowManager->isGuiMode()) {
            mWorld->getWorldModel().letSpareCellGo();
        }

        // update game state
        {
            ScopedProfile<UserStatsType::State> profile(statsEpoch, frameNumber, frameStats);
            mStateManager->update(frametime);
        }

        mHost->beforeFrame();

        bool paused = mWorld->getTimeManager()->isPaused();

        {
            ScopedProfile<UserStatsType::Script> profile(statsEpoch, frameNumber, frameStats);

            if (mStateManager->getState() != MWBase::StateManager::State_NoGame) {
                if (!mWindowManager->containsMode(MWGui::GM_MainMenu) || !paused) {
                    if (mWorld->getScriptsEnabled()) {
                        // local scripts
                        executeLocalScripts();

                        // global scripts
                        mScriptManager->getGlobalScripts().run();
                    }

                    mWorld->getWorldScene().markCellAsUnchanged();
                }

                // What the scripts just did to the globals and the journal, told before the frame
                // draws the distance it moves — and told at all where scripts are off, since a new
                // game's gates have never been.
                mScriptManager->updateVisibilityGates();

                if (!paused) {
                    const bool held = mHost->holdsGameClock();
                    double hours = held
                        ? 0.0
                        : static_cast<double>(frametime * mWorld->getTimeManager()->getGameTimeScale()) / 3600.0;
                    mWorld->advanceTime(hours, true);
                    mWorld->rechargeItems(frametime, true);
                }
            }
        }

        // update mechanics
        {
            ScopedProfile<UserStatsType::Mechanics> profile(statsEpoch, frameNumber, frameStats);

            if (mStateManager->getState() != MWBase::StateManager::State_NoGame) {
                mMechanicsManager->update(frametime, paused);
            }

            if (mStateManager->getState() == MWBase::StateManager::State_Running) {
                MWWorld::Ptr player = mWorld->getPlayerPtr();
                if (!paused && player.getClass().getCreatureStats(player).isDead()) {
                    mStateManager->endGame();
                }
            }
        }

        // update physics
        {
            ScopedProfile<UserStatsType::Physics> profile(statsEpoch, frameNumber, frameStats);

            if (mStateManager->getState() != MWBase::StateManager::State_NoGame) {
                mWorld->updatePhysics(frametime, paused, statsEpoch, frameNumber, frameStats);
            }
        }

        // update world
        {
            ScopedProfile<UserStatsType::World> profile(statsEpoch, frameNumber, frameStats);

            if (mStateManager->getState() != MWBase::StateManager::State_NoGame) {
                mWorld->update(frametime, paused);
            }
        }

        // update GUI
        {
            ScopedProfile<UserStatsType::Gui> profile(statsEpoch, frameNumber, frameStats);
            mWindowManager->update(frametime);
        }
    } catch (const std::exception& e) {
        Log(Debug::Error) << "Error in frame: " << e.what();
    }

    const bool reportResource = stats->collectStats("resource");

    if (reportResource) {
        stats->setAttribute(frameNumber, "UnrefQueue", static_cast<double>(mUnrefQueue->getSize()));
    }

    mUnrefQueue->flush(*mWorkQueue);

    if (reportResource) {
        stats->setAttribute(frameNumber, "FrameNumber", frameNumber);

        mResourceSystem->reportStats(frameNumber, stats);

        stats->setAttribute(frameNumber, "WorkQueue", static_cast<double>(mWorkQueue->getNumItems()));
        stats->setAttribute(frameNumber, "WorkThread", static_cast<double>(mWorkQueue->getNumActiveThreads()));

        mMechanicsManager->reportStats(frameNumber, frameStats);
        mWorld->reportStats(frameNumber, frameStats);
        mLuaManager->reportStats(frameNumber, frameStats);

        stats->setAttribute(frameNumber, "StringRefId Count", static_cast<double>(ESM::StringRefId::totalCount()));
    }

    mRenderer->eventTraversal();
    mWorld->getRenderingManager()->describeFrame();
    mRenderer->updateTraversal();

    // update focus object for GUI
    {
        ScopedProfile<UserStatsType::Focus> profile(statsEpoch, frameNumber, frameStats);
        mWorld->updateFocusObject();
    }

    // if there is a separate Lua thread, it starts the update now
    mLuaWorker->allowUpdate(statsEpoch, frameNumber, frameStats);

    mWorld->getRenderingManager()->renderFrame();

    mLuaWorker->finishUpdate(statsEpoch, frameNumber, frameStats);

    mHost->afterFrame();

    // The Lua state is unused until the next frame starts: the worker collects
    // garbage through the frame tail and the framerate-limiter sleep.
    mLuaWorker->gc();

    return true;
}

OMW::Engine::Engine(
    Files::ConfigurationManager& configurationManager,
    Threads::ThreadSystem& threads,
    Disk::FileSystem& disk,
    Vitals::Board& board
)
    : mDisk(disk)
    , mFileCollections(disk)
    , mCfgMgr(configurationManager)
    , mThreads(threads)
    , mBoard(board) {
    const SDL_InitFlags flags = SDL_INIT_VIDEO | SDL_INIT_GAMEPAD | SDL_INIT_JOYSTICK | SDL_INIT_SENSOR;
    if (SDL_WasInit(flags) == 0) {
        // **The Steam Deck's own controls come from the kernel, or from Steam where it runs**: SDL's driver for them
        // sends the controller three reports every 200 polls and waits for each, 8 ms of a frame on the thread that
        // polls. Read as the joysticks start, and the environment may still turn the driver on.
        SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI_STEAMDECK, "0");
        if (!SDL_Init(flags)) {
            throw std::runtime_error("Could not initialize SDL! " + std::string(SDL_GetError()));
        }
    }
}

OMW::Engine::~Engine() {
    mContentRead = nullptr;

    // **The threads that read the managers end before the managers do.** A frame the renderer threw
    // out of on purpose left the Lua worker inside its update; and the ray tracer's cell reader marks
    // the visibility gates through the script manager until the world's renderer lets it go.
    mLuaWorker = nullptr;

    if (mScreenCaptureOperation != nullptr) {
        mScreenCaptureOperation->stop();
        mScreenCaptureOperation = nullptr;
    }

    mMechanicsManager = nullptr;
    mDialogueManager = nullptr;
    mJournal = nullptr;
    mWindowManager = nullptr;
    // What sounds holds its cell.
    if (mSoundManager != nullptr) {
        mSoundManager->clear();
    }
    mWorld = nullptr;
    mScriptManager = nullptr;
    mSoundManager = nullptr;
    mInputManager = nullptr;
    mRendererKeys = nullptr;
    mStateManager = nullptr;
    mLuaManager = nullptr;
    mL10nManager = nullptr;

    mScriptContext = nullptr;

    mUnrefQueue = nullptr;
    mWorkQueue = nullptr;

    mRenderer = nullptr;

    mResourceSystem.reset();

    mEncoder = nullptr;

    SDL_Quit();

    Log(Debug::Info) << "Quitting peacefully.";
}

// Set data dir

void OMW::Engine::setDataDirs(Files::PathContainer dataDirs) {
    mDataDirs = std::move(dataDirs);
}

// Add BSA archive
void OMW::Engine::addArchive(const std::string& archive) {
    mArchives.push_back(archive);
}

// Set resource dir
void OMW::Engine::setResourceDir(const std::filesystem::path& parResDir) {
    mResDir = parResDir;
    if (const Result<std::string, Platform::IoError> version = mDisk.readText(mResDir / "version");
        !version.isOk() || !Version::checkResourcesVersion(version.value())) {
        Log(Debug::Error) << "Resources dir " << mResDir
                          << " doesn't match OpenMW binary, the game may work incorrectly.";
    }
}

// Set start cell name
void OMW::Engine::setCell(const std::string& cellName) {
    mCellName = cellName;
}

void OMW::Engine::addContentFile(const std::string& file) {
    mContentFiles.push_back(file);
}

void OMW::Engine::addGroundcoverFile(const std::string& file) {
    mGroundcoverFiles.emplace_back(file);
}

void OMW::Engine::setSkipMenu(bool skipMenu, bool newGame) {
    mSkipMenu = skipMenu;
    mNewGame = newGame;
}

void OMW::Engine::setWindowIcon() {
    const auto windowIcon = mResDir / "openmw.png";
    std::string icon;
    if (const Result<void, Platform::IoError> read = mDisk.readWhole(windowIcon, icon, Platform::sUnbounded);
        !read.isOk()) {
        Log(Debug::Error) << "Error: Failed to read " << windowIcon << ": " << read.error().mCode.message();
        return;
    }
    osgDB::ReaderWriter* reader = osgDB::Registry::instance()->getReaderWriterForExtension("png");
    if (!reader) {
        Log(Debug::Error) << "Error: Failed to read window icon, no png readerwriter found";
        return;
    }
    std::istringstream windowIconStream(std::move(icon));
    osgDB::ReaderWriter::ReadResult result = reader->readImage(windowIconStream);
    if (!result.success()) {
        Log(Debug::Error) << "Error: Failed to read " << windowIcon << ": " << result.message() << " code "
                          << result.status();
    } else {
        osg::ref_ptr<osg::Image> image = result.getImage();
        auto surface = SDLUtil::imageToSurface(image, true);
        SDL_SetWindowIcon(mRenderer->getWindow(), surface.get());
    }
}

void OMW::Engine::startReading() {
    mCfgMgr.filterOutNonExistingPaths(mDataDirs);
    mDataDirs.insert(mDataDirs.begin(), mResDir / "vfs");
    mFileCollections = Files::Collections(mDisk, mDataDirs);

    mVFS = std::make_unique<VFS::Manager>();
    Bsa::registerArchives(
        mDisk, mVFS.get(), mFileCollections, mArchives, true, Settings::general().mIgnoredDataNames,
        &mEncoder.get()->getStatelessEncoder()
    );

    mContent = std::make_unique<MWWorld::LoadedContent>();
    mContentRead = std::make_unique<MWWorld::ContentRead>(
        mThreads, mDisk,
        MWWorld::ContentList{
            .mFolders = mFileCollections,
            .mFiles = mContentFiles,
            .mGroundcoverFiles = Settings::groundcover().mEnabled ? mGroundcoverFiles : std::vector<std::string>{},
            .mEncoding = mEncoding,
        },
        *mVFS, *mContent
    );
}

void OMW::Engine::prepareEngine() {
    const std::optional<std::filesystem::path> hostSaves = mHost->getSavesFolder();
    mStateManager = std::make_unique<MWState::StateManager>(
        mDisk, mBoard, hostSaves.value_or(mCfgMgr.getUserDataPath() / "saves"), mContentFiles
    );
    mEnvironment.setStateManager(*mStateManager);

    osg::ref_ptr<osg::Group> rootNode(new osg::Group);
    mRenderer->setTraversalRoot(*rootNode);

    mResourceSystem = std::make_unique<Resource::ResourceSystem>(
        mThreads, mBoard, mVFS.get(), Settings::cells().mCacheExpiryDelay, &mEncoder.get()->getStatelessEncoder()
    );
    mRenderer->prepareResources(*mResourceSystem);
    mResourceSystem->getSceneManager()->setUnRefImageDataAfterApply(
        false
    ); // keep to Off for now to allow better state sharing
    mResourceSystem->getSceneManager()->setFilterSettings(
        Settings::general().mTextureMagFilter, Settings::general().mTextureMinFilter,
        Settings::general().mTextureMipmap, static_cast<float>(Settings::general().mAnisotropy)
    );
    mEnvironment.setResourceSystem(*mResourceSystem);

    mWorkQueue = std::make_shared<SceneUtil::WorkQueue>(mThreads, Settings::cells().mPreloadNumThreads);
    mUnrefQueue = std::make_unique<SceneUtil::UnrefQueue>();

    mL10nManager = std::make_unique<L10n::Manager>(mVFS.get());
    mL10nManager->setPreferredLocales(Settings::general().mPreferredLocales, Settings::general().mGmstOverridesL10n);
    mEnvironment.setL10nManager(*mL10nManager);

    mLuaManager = std::make_unique<MWLua::LuaManager>(mDisk, mBoard, mVFS.get(), mResDir / "lua_libs");
    mEnvironment.setLuaManager(*mLuaManager);

    // Create sound system
    mSoundManager = std::make_unique<MWSound::SoundManager>(mThreads, mVFS.get(), mUseSound);
    mEnvironment.setSoundManager(*mSoundManager);

    // Create the world
    mWorld = std::make_unique<MWWorld::World>(
        mThreads, mDisk, mBoard, *mContent, mResourceSystem.get(), mActivationDistanceOverride, mCellName,
        mCfgMgr.getUserDataPath(), mHost->getStoresFolder(mCfgMgr.getCachePath())
    );
    mEnvironment.setWorld(*mWorld);
    mEnvironment.setWorldModel(mWorld->getWorldModel());
    mEnvironment.setESMStore(mWorld->getStore());

    const MWWorld::Store<ESM::GameSetting>* gmst = &mWorld->getStore().get<ESM::GameSetting>();
    mL10nManager->setGmstLoader(
        [this, gmst,
            misses = std::set<std::string, CiComp>()](std::string_view gmstName) mutable -> const std::string* {
            if (mContentRead != nullptr) {
                Log(Debug::Error) << "GMST " << gmstName << " asked for before the content is read";
                return nullptr;
            }
            const ESM::GameSetting* res = gmst->search(gmstName);
            if (res && res->mValue.getType() == ESM::VT_String) {
                return &res->mValue.getString();
            }
            if (misses.emplace(gmstName).second) {
                Log(Debug::Error) << "GMST " << gmstName << " not found";
            }
            return nullptr;
        }
    );

    // Load translation data
    mTranslationDataStorage.setEncoder(mEncoder.get());
    for (auto& mContentFile : mContentFiles) {
        mTranslationDataStorage.loadTranslationData(mDisk, mFileCollections, mContentFile);
    }

    Compiler::registerExtensions(mExtensions);

    // Create script system
    mScriptContext = std::make_unique<MWScript::CompilerContext>(MWScript::CompilerContext::Type_Full);
    mScriptContext->setExtensions(&mExtensions);

    mScriptManager
        = std::make_unique<MWScript::ScriptManager>(mBoard, mWorld->getStore(), *mScriptContext, mWarningsMode);
    mEnvironment.setScriptManager(*mScriptManager);

    // Create game mechanics system
    mMechanicsManager = std::make_unique<MWMechanics::MechanicsManager>();
    mEnvironment.setMechanicsManager(*mMechanicsManager);

    // Create dialog system
    mJournal = std::make_unique<MWDialogue::Journal>();
    mEnvironment.setJournal(*mJournal);

    mDialogueManager = std::make_unique<MWDialogue::DialogueManager>(mExtensions, mTranslationDataStorage);
    mEnvironment.setDialogueManager(*mDialogueManager);

    mLuaManager->loadPermanentStorage(mCfgMgr.getUserConfigPath());
    mLuaManager->initPreLoad();

    mScreenCaptureOperation = new SceneUtil::AsyncScreenCaptureOperation(
        mWorkQueue,
        new SceneUtil::WriteScreenshotToFileOperation(
            mDisk, mCfgMgr.getScreenshotPath(), Settings::general().mScreenshotFormat,
            Settings::general().mNotifyOnSavedScreenshot ? std::function<void(std::string)>(ScreenCaptureMessageBox{})
                                                         : std::function<void(std::string)>(IgnoreString{})
        )
    );

    mRenderer->setScreenshotWriter(*mScreenCaptureOperation);

    // Create input and UI to set up a bootstrapping environment for
    // showing a loading screen and keeping the window responsive while doing so

    const auto keybinderUser = mCfgMgr.getUserConfigPath() / "input_v3.xml";
    bool keybinderUserExists = mDisk.exists(keybinderUser);
    if (!keybinderUserExists) {
        const auto input2 = (mCfgMgr.getUserConfigPath() / "input_v2.xml");
        if (mDisk.exists(input2)) {
            // Thrown, as the defaults would be saved in the old bindings' place.
            std::string bindings;
            Result<void, Platform::IoError> copied = mDisk.readWhole(input2, bindings, Platform::sUnbounded);
            if (copied.isOk()) {
                copied = mDisk.writeWhole(keybinderUser, bindings, Platform::Durability::Whole);
            }
            if (!copied.isOk()) {
                throw std::filesystem::filesystem_error(
                    "the key bindings could not be copied", input2, keybinderUser, copied.error().mCode
                );
            }
            keybinderUserExists = true;
            Log(Debug::Info) << "Loading keybindings file: " << keybinderUser;
        }
    } else {
        Log(Debug::Info) << "Loading keybindings file: " << keybinderUser;
    }

    const auto userdefault = mCfgMgr.getUserConfigPath() / "gamecontrollerdb.txt";
    const auto localdefault = mCfgMgr.getLocalPath() / "gamecontrollerdb.txt";

    std::filesystem::path userGameControllerdb;
    if (mDisk.exists(userdefault)) {
        userGameControllerdb = userdefault;
    }

    std::filesystem::path gameControllerdb;
    if (mDisk.exists(localdefault)) {
        gameControllerdb = localdefault;
    } else if (!mCfgMgr.getGlobalPath().empty()) {
        const auto globaldefault = mCfgMgr.getGlobalPath() / "gamecontrollerdb.txt";
        if (mDisk.exists(globaldefault)) {
            gameControllerdb = globaldefault;
        }
    }
    // else if it doesn't exist, pass in an empty path

    // gui needs our shaders path before everything else
    mResourceSystem->getSceneManager()->setShaderPath(mDisk, mResDir / "shaders");

    mWindowManager = std::make_unique<MWGui::WindowManager>(
        mThreads, mDisk, *mRenderer, mResourceSystem.get(), mWorkQueue, mCfgMgr.getLogPath(), mScriptConsoleMode,
        mTranslationDataStorage, mEncoding, mExportFonts, Version::getOpenmwVersionDescription(), mCfgMgr
    );
    mWindowManager->setScriptMessageBoxesShown(mHost->showsScriptMessageBoxes());
    mEnvironment.setWindowManager(*mWindowManager);

    mRendererKeys = std::make_unique<MWInput::RendererKeys>(*mRenderer);
    mInputManager = std::make_unique<MWInput::InputManager>(
        mDisk, *mRenderer, std::make_unique<SDLUtil::InputWrapper>(mRenderer->getWindow(), *mRendererKeys, mGrab),
        keybinderUser, keybinderUserExists, userGameControllerdb, gameControllerdb
    );
    mEnvironment.setInputManager(*mInputManager);
}

void OMW::Engine::load() {
    constexpr std::array always{
        StartJob{ .mName = "content", .mWeight = 3.5f, .mRun = &Engine::loadContent },
        StartJob{ .mName = "content set-up", .mWeight = 0.5f, .mRun = &Engine::setUpContent },
        StartJob{ .mName = "renderer", .mWeight = 5.f, .mRun = &Engine::prepareRenderer },
        StartJob{ .mName = "navigation", .mWeight = 3.f, .mRun = &Engine::prepareNavigation },
        StartJob{ .mName = "world", .mWeight = 1.f, .mRun = &Engine::startWorld },
    };
    std::vector<StartJob> jobs(always.begin(), always.end());
    if (!mSaveGameFile.empty()) {
        jobs.push_back(StartJob{ .mName = "save", .mWeight = 4.f, .mRun = &Engine::openSave });
    } else if (mSkipMenu) {
        jobs.push_back(StartJob{ .mName = "new game", .mWeight = 2.f, .mRun = &Engine::startNewGame });
    }

    std::vector<Loading::Stage> stages;
    stages.reserve(jobs.size());
    for (const StartJob& job : jobs) {
        stages.push_back(Loading::Stage{ .mLabel = {}, .mWeight = job.mWeight });
    }

    Loading::Listener& screen = *mWindowManager->getLoadingScreen();
    const Loading::ScopedLoad load(&screen);
    screen.setStages(stages);
    // The first thing seen is the loading screen, before any of the work it stands over.
    mRenderer->showWindow();
    screen.increaseProgress(0);
    for (const StartJob& job : jobs) {
        screen.startStage();
        const Loading::ScopedLoad own(&screen);
        const auto start = std::chrono::steady_clock::now();
        (this->*job.mRun)(screen);
        const std::chrono::duration<double, std::milli> took = std::chrono::steady_clock::now() - start;
        Log(Debug::Info) << std::format("Start: {} in {:.0f} ms", job.mName, took.count());
    }
}

void OMW::Engine::loadContent(Loading::Listener& screen) {
    mContentRead->finish(screen);
    mContentRead = nullptr;
    mWindowManager->setStore(mWorld->getStore());
}

void OMW::Engine::setUpContent(Loading::Listener& screen) {
    mWorld->setUpContent(mContentFiles, screen);
    mSoundManager->warmStoreSounds();
}

void OMW::Engine::prepareRenderer(Loading::Listener& screen) {
    mRenderer->prepareContent(mWorld->getStore(), screen);
}

void OMW::Engine::prepareNavigation(Loading::Listener& screen) {
    mWorld->prepareNavigation(mFileCollections, screen);
}

void OMW::Engine::startWorld(Loading::Listener& screen) {
    screen.setLabel("#{OMWEngine:InitializingData}");
    screen.increaseProgress(0);

    // Before the world stands a renderer up, whose distance reads the gates from its own threads.
    mScriptManager->buildVisibilityGates();

    mWorld->init(*mRenderer, &mRenderer->getTraversalRoot(), mWorkQueue, *mUnrefQueue);
    mEnvironment.setWorldScene(mWorld->getWorldScene());
    mWorld->setupPlayer();
    mWorld->setRandomSeed(mRandomSeed);
    mWindowManager->initUI();
    mLuaManager->initPostLoad();

    // scripts
    if (mCompileAll) {
        std::pair<std::int32_t, std::int32_t> result = mScriptManager->compileAll();
        if (result.first) {
            Log(Debug::Info) << "compiled " << result.second << " of " << result.first << " scripts ("
                             << 100 * static_cast<double>(result.second) / result.first << "%)";
        }
    }
    if (mCompileAllDialogue) {
        std::pair<std::int32_t, std::int32_t> result = MWDialogue::ScriptTest::compileAll(&mExtensions, mWarningsMode);
        if (result.first) {
            Log(Debug::Info) << "compiled " << result.second << " of " << result.first << " dialogue scripts ("
                             << 100 * static_cast<double>(result.second) / result.first << "%)";
        }
    }

    // starts a separate lua thread if "lua num threads" > 0
    mFrameStats = std::make_unique<StageFigures>(mBoard, mLongestStage, mRenderer->getStats());
    mLuaWorker = std::make_unique<MWLua::Worker>(mThreads, *mLuaManager);
}

void OMW::Engine::openSave(Loading::Listener& /*screen*/) {
    if (!mStateManager->hasQuitRequest()) {
        mStateManager->loadGame(mSaveGameFile);
    }
}

void OMW::Engine::startNewGame(Loading::Listener& /*screen*/) {
    if (mStateManager->hasQuitRequest()) {
        return;
    }
    // As the main menu leaves its own: the game's first scripts ask for `MenuMode`.
    mWindowManager->removeGuiMode(MWGui::GM_LoadingWallpaper);
    mStateManager->newGame(!mNewGame);
}

void OMW::Engine::openMainMenu() {
    // Before either logo, so nothing stands between them and the menu.
    mWindowManager->pushGuiMode(MWGui::GM_MainMenu);

    const std::string_view companyLogo = Fallback::Map::getString("Movies_Company_Logo");
    if (!companyLogo.empty()) {
        mWindowManager->playVideo(companyLogo, /*allowSkipping*/ true);
    }

    if (mVFS->exists(MWSound::titleMusic)) {
        mSoundManager->streamMusic(MWSound::titleMusic, MWSound::MusicType::Normal);
    } else {
        Log(Debug::Warning) << "Title music not found";
    }

    const std::string_view logo = Fallback::Map::getString("Movies_Morrowind_Logo");
    if (!logo.empty()) {
        mWindowManager->playVideo(logo, /*allowSkipping*/ true, /*overrideSounds*/ false);
    }
}

// Initialise and enter main loop.
void OMW::Engine::go() {
    assert(!mContentFiles.empty());
    assert(mHost != nullptr);

    Log(Debug::Info) << "OSG version: " << osgGetVersion();
    const std::int32_t sdlVersion = SDL_GetVersion();
    Log(Debug::Info) << "SDL version: " << SDL_VERSIONNUM_MAJOR(sdlVersion) << "." << SDL_VERSIONNUM_MINOR(sdlVersion)
                     << "." << SDL_VERSIONNUM_MICRO(sdlVersion);

    Common::Rng::init(mRandomSeed);

    Settings::ShaderManager::get().load(mDisk, mCfgMgr.getUserConfigPath() / "shaders.yaml");

    MWClass::registerClasses();

    // Create encoder
    mEncoder = std::make_unique<ToUTF8::Utf8Encoder>(mEncoding);

    // The clock every frame is measured by, made once here and read by the renderer from now on:
    // a host that states a step makes a run that repeats itself, and the played game follows the
    // wall.
    mClock = MWRender::LoopClock(mHost->getFrameStep());

    // Decided once, before the window exists
    const MWRender::RendererSpec spec{ .mThreads = mThreads,
        .mDisk = mDisk,
        .mBoard = mBoard,
        .mClock = mClock,
        .mLongestStage = mLongestStage,
        .mFrameRateLimit = Settings::video().mFramerateLimit,
        .mCachePath = mCfgMgr.getCachePath(),
        .mUserLocalData = mCfgMgr.getUserLocalDataPath(),
        .mGameFiles = mCfgMgr.getLocalPath() };
    // Beside the window and the renderer, which take as long.
    startReading();
    mRenderer = mHost->createRenderer(spec);

    setWindowIcon();

    mEnvironment.setFrameRateLimit(Settings::video().mFramerateLimit);

    prepareEngine();

    load();

    // A save on the command line, or a new game, is open by now.
    if (mSaveGameFile.empty() && !mSkipMenu && !mStateManager->hasQuitRequest()) {
        openMainMenu();
    }

    if (!mStartupScript.empty() && mStateManager->getState() == MWState::StateManager::State_Running) {
        mWindowManager->executeInConsole(mStartupScript);
    }

    // Start the main rendering loop
    MWWorld::DateTimeManager& timeManager = *mWorld->getTimeManager();
    while (!mStateManager->hasQuitRequest()) {
        // The renderer holds the frame to the frame-rate limit and moves the clock by what the wall
        // says the last frame took, which a host's stated step overrules. Before input, because
        // what is read after this is what the frame shows.
        const double dt = mRenderer->openFrame() * static_cast<double>(timeManager.getSimulationTimeScale());

        mRenderer->advance(timeManager.getRenderingSimulationTime());

        const std::uint32_t frameNumber = mRenderer->getFrameStamp().getFrameNumber();

        if (!frame(frameNumber, static_cast<float>(dt))) {
            const Common::WaitScope waited("a hidden window");
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
            continue;
        }
        timeManager.updateIsPaused();
        if (!timeManager.isPaused()) {
            timeManager.setSimulationTime(timeManager.getSimulationTime() + dt);
            timeManager.setRenderingSimulationTime(timeManager.getRenderingSimulationTime() + dt);
        }
    }

    mLuaWorker->join();

    // Save user settings
    Settings::Manager::saveUser(mDisk, mCfgMgr.getUserConfigPath() / "settings.cfg");
    Settings::ShaderManager::get().save(mDisk);
    mLuaManager->savePermanentStorage(mCfgMgr.getUserConfigPath());
}

void OMW::Engine::setCompileAll(bool all) {
    mCompileAll = all;
}

void OMW::Engine::setCompileAllDialogue(bool all) {
    mCompileAllDialogue = all;
}

void OMW::Engine::setSoundUsage(bool soundUsage) {
    mUseSound = soundUsage;
}

void OMW::Engine::setEncoding(const ToUTF8::FromType& encoding) {
    mEncoding = encoding;
}

void OMW::Engine::setScriptConsoleMode(bool enabled) {
    mScriptConsoleMode = enabled;
}

void OMW::Engine::setStartupScript(const std::filesystem::path& path) {
    mStartupScript = path;
}

void OMW::Engine::setActivationDistanceOverride(std::int32_t distance) {
    mActivationDistanceOverride = distance;
}

void OMW::Engine::setWarningsMode(std::int32_t mode) {
    mWarningsMode = mode;
}

void OMW::Engine::enableFontExport(bool exportFonts) {
    mExportFonts = exportFonts;
}

void OMW::Engine::setSaveGameFile(const std::filesystem::path& savegame) {
    mSaveGameFile = savegame;
}

void OMW::Engine::setRandomSeed(std::uint32_t seed) {
    mRandomSeed = seed;
}
