#pragma once

#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <string_view>

#include <osg/ref_ptr>

#include <apps/openmw/mwbase/environment.hpp>
#include <apps/openmw/mwrender/loopclock.hpp>
#include <components/compiler/extensions.hpp>
#include <components/debug/debuglog.hpp>
#include <components/debug/longeststage.hpp>
#include <components/esm/refid.hpp>
#include <components/files/collections.hpp>
#include <components/settings/settings.hpp>
#include <components/translation/translation.hpp>

namespace Disk {
class FileSystem;
}

namespace Threads {
class ThreadSystem;
}

namespace Vitals {
class Board;
}

namespace Resource {
class ResourceSystem;
}

namespace SceneUtil {
class WorkQueue;
class AsyncScreenCaptureOperation;
class UnrefQueue;
} // namespace SceneUtil

namespace VFS {
class Manager;
}

namespace Compiler {
class Context;
}

namespace MWLua {
class LuaManager;
class Worker;
} // namespace MWLua

namespace Debug {
class FrameStats;
}

namespace Loading {
class Listener;
}

namespace Files {
struct ConfigurationManager;
}

namespace MWState {
class StateManager;
}

namespace MWGui {
class WindowManager;
}

namespace MWRender {
class Renderer;
struct RendererSpec;
} // namespace MWRender

namespace MWInput {
class InputManager;
class RendererKeys;
} // namespace MWInput

namespace MWSound {
class SoundManager;
}

namespace MWWorld {
class World;
class ContentRead;
struct LoadedContent;
} // namespace MWWorld

namespace MWScript {
class ScriptManager;
}

namespace MWMechanics {
class MechanicsManager;
}

namespace MWDialogue {
class DialogueManager;
}

namespace MWDialogue {
class Journal;
}

namespace L10n {
class Manager;
}

struct SDL_Window;

namespace OMW {
/// Who runs the engine, one in every run: the played game (`MWRender::PlayedHost`), which makes the
/// renderer and leaves the rest at the defaults, or a harness with a clock of its own and a schedule
/// to run against the world. Everything the run decides is the host's, and the renderer only draws.
class EngineHost {
public:
    virtual ~EngineHost() = default;

    /// The renderer `go` runs, made once before the window exists.
    virtual std::unique_ptr<MWRender::Renderer> createRenderer(const MWRender::RendererSpec& spec) = 0;

    /// How long every frame stands for, in seconds, or nothing to follow the wall: what the
    /// engine's clock is made with (`MWRender::LoopClock`).
    virtual std::optional<float> getFrameStep() const { return std::nullopt; }

    /// The point ahead of the frame where the world is the calling thread's alone, for a host
    /// with a schedule: a teleport, an aimed camera, a turned sky, each a change to the
    /// simulation. From `Engine::frame` and from nowhere else, because a loading screen drives
    /// frames of its own and a teleport made from inside one re-enters it.
    virtual void beforeFrame() {}

    /// The frame is drawn and shown, and the scripts that ran beside the draw are done: where a host reads or changes
    /// the game behind a frame. From `Engine::frame` alone, as `beforeFrame` is.
    virtual void afterFrame() {}

    /// Whether the host stated the game's hour itself in this frame's `beforeFrame`, so the
    /// engine's clock leaves it where the host put it. **The clock and not its time scale**,
    /// which everything paced in game time reads as well — an AI package's hours, the sky's own
    /// clock — and which a world whose hour is posed keeps running as the played game does.
    virtual bool holdsGameClock() const { return false; }

    /// Whether a content script's message box is shown. A box pauses the world until it is
    /// answered, so a host that does not want the world stopped shows none
    /// (`MWBase::WindowManager::scriptMessageBox`); the engine's own boxes still are. Asked once,
    /// as the window manager is made.
    virtual bool showsScriptMessageBoxes() const { return true; }

    /// Where the game's saves go, or nothing for the player's own under the user data. A host
    /// whose world the player's saves must never hold — god mode, a boosted character, its own
    /// scripts in the content list — names a folder of its own. Asked once, as the state manager
    /// is made.
    virtual std::optional<std::filesystem::path> getSavesFolder() const { return std::nullopt; }

    /// Where what the world derives from the content is kept across sessions, each store in a folder of its own, or
    /// nothing for nowhere. `cache` is the player's. Asked once, as the world is made.
    virtual std::optional<std::filesystem::path> getStoresFolder(const std::filesystem::path& cache) const {
        return cache;
    }
};

/// \brief Main engine class, that brings together all the components of OpenMW
class Engine {
    std::unique_ptr<VFS::Manager> mVFS;
    std::unique_ptr<Resource::ResourceSystem> mResourceSystem;
    std::shared_ptr<SceneUtil::WorkQueue> mWorkQueue;
    std::unique_ptr<SceneUtil::UnrefQueue> mUnrefQueue;
    std::unique_ptr<MWWorld::LoadedContent> mContent;
    /// Null once `mContent` is whole.
    std::unique_ptr<MWWorld::ContentRead> mContentRead;
    std::unique_ptr<MWWorld::World> mWorld;
    std::unique_ptr<MWSound::SoundManager> mSoundManager;
    std::unique_ptr<MWScript::ScriptManager> mScriptManager;
    std::unique_ptr<MWGui::WindowManager> mWindowManager;
    std::unique_ptr<MWMechanics::MechanicsManager> mMechanicsManager;
    std::unique_ptr<MWDialogue::DialogueManager> mDialogueManager;
    std::unique_ptr<MWDialogue::Journal> mJournal;
    // Before the input manager, whose wrapper hands it the window's own keys.
    std::unique_ptr<MWInput::RendererKeys> mRendererKeys;
    std::unique_ptr<MWInput::InputManager> mInputManager;
    std::unique_ptr<MWState::StateManager> mStateManager;
    std::unique_ptr<MWLua::LuaManager> mLuaManager;
    // Outlives mLuaWorker, which reports into it from its own thread
    std::unique_ptr<Debug::FrameStats> mFrameStats;
    std::unique_ptr<MWLua::Worker> mLuaWorker;
    std::unique_ptr<L10n::Manager> mL10nManager;
    MWBase::Environment mEnvironment;
    ToUTF8::FromType mEncoding = ToUTF8::WINDOWS_1252;
    std::unique_ptr<ToUTF8::Utf8Encoder> mEncoder;
    Files::PathContainer mDataDirs;
    std::vector<std::string> mArchives;
    std::filesystem::path mResDir;
    std::unique_ptr<MWRender::Renderer> mRenderer;
    osg::ref_ptr<SceneUtil::AsyncScreenCaptureOperation> mScreenCaptureOperation;
    std::string mCellName;
    std::vector<std::string> mContentFiles;
    std::vector<std::string> mGroundcoverFiles;

    bool mSkipMenu = false;
    bool mUseSound = true;
    bool mCompileAll = false;
    bool mCompileAllDialogue = false;
    std::int32_t mWarningsMode = 1;
    std::string mFocusName;
    bool mScriptConsoleMode = false;
    std::filesystem::path mStartupScript;
    std::int32_t mActivationDistanceOverride = -1;
    std::filesystem::path mSaveGameFile;
    // Grab mouse?
    bool mGrab = true;
    EngineHost* mHost = nullptr;
    MWRender::LoopClock mClock;

    /// Which stage of the update the frame now open stood longest in.
    Debug::LongestStage mLongestStage;

    bool mExportFonts = false;
    std::uint32_t mRandomSeed = 0;

    Compiler::Extensions mExtensions;
    std::unique_ptr<Compiler::Context> mScriptContext;

    Disk::FileSystem& mDisk;
    Files::Collections mFileCollections;
    Translation::Storage mTranslationDataStorage;
    bool mNewGame = false;

    Files::ConfigurationManager& mCfgMgr;
    Threads::ThreadSystem& mThreads;
    Vitals::Board& mBoard;

    // not implemented

    void executeLocalScripts();

    bool frame(std::uint32_t frameNumber, float frametime);

    /// Opens the archives, and starts reading the content files into `mContent`.
    void startReading();

    /// Makes what the loading screen itself needs, and what holds the content once it is read.
    void prepareEngine();

    /// One step of the start.
    struct StartJob {
        /// What the log calls it.
        std::string_view mName;
        /// The step's share of the bar, beside the others'.
        float mWeight;
        void (Engine::*mRun)(Loading::Listener& screen);
    };

    /// **All of the start's work, under one loading screen**: a new step is a line in its table.
    void load();

    void loadContent(Loading::Listener& screen);
    void setUpContent(Loading::Listener& screen);
    void prepareRenderer(Loading::Listener& screen);
    void prepareNavigation(Loading::Listener& screen);

    /// What stands on the content: the world, its player, the windows and the scripts.
    void startWorld(Loading::Listener& screen);

    /// Loads the save the command line named, but where the player asked to quit meanwhile.
    void openSave(Loading::Listener& screen);
    /// Starts the game the command line asked for in place of the menu, but where the player asked to quit meanwhile.
    void startNewGame(Loading::Listener& screen);

    void openMainMenu();

    void setWindowIcon();

public:
    Engine(const Engine&) = delete;
    Engine& operator=(const Engine&) = delete;
    /// All of them outlive the engine.
    Engine(
        Files::ConfigurationManager& configurationManager,
        Threads::ThreadSystem& threads,
        Disk::FileSystem& disk,
        Vitals::Board& board
    );
    virtual ~Engine();

    /// Set data dirs
    void setDataDirs(Files::PathContainer dataDirs);

    /// Add BSA archive
    void addArchive(const std::string& archive);

    /// Set resource dir
    void setResourceDir(const std::filesystem::path& parResDir);

    /// Set start cell name
    void setCell(const std::string& cellName);

    /**
     * @brief addContentFile - Adds content file (ie. esm/esp, or omwgame/omwaddon) to the content files container.
     * @param file - filename (extension is required)
     */
    void addContentFile(const std::string& file);
    void addGroundcoverFile(const std::string& file);

    /// Disable or enable all sounds
    void setSoundUsage(bool soundUsage);

    /// Skip main menu and go directly into the game
    ///
    /// \param newGame Start a new game instead off dumping the player into the game
    /// (ignored if !skipMenu).
    void setSkipMenu(bool skipMenu, bool newGame);

    void setGrabMouse(bool grab) { mGrab = grab; }

    /// Who runs this engine: set before `go`, and outliving it.
    void setHost(EngineHost& host) { mHost = &host; }

    /// Initialise and enter main loop.
    void go();

    /// Compile all scripts (excludign dialogue scripts) at startup?
    void setCompileAll(bool all);

    /// Compile all dialogue scripts at startup?
    void setCompileAllDialogue(bool all);

    /// Font encoding
    void setEncoding(const ToUTF8::FromType& encoding);

    /// Enable console-only script functionality
    void setScriptConsoleMode(bool enabled);

    /// Set path for a script that is run on startup in the console.
    void setStartupScript(const std::filesystem::path& path);

    /// Override the game setting specified activation distance.
    void setActivationDistanceOverride(std::int32_t distance);

    void setWarningsMode(std::int32_t mode);

    void enableFontExport(bool exportFonts);

    /// Set the save game file to load after initialising the engine.
    void setSaveGameFile(const std::filesystem::path& savegame);

    void setRandomSeed(std::uint32_t seed);
};
} // namespace OMW
