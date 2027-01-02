#pragma once

#include <cstdint>
#include <filesystem>
#include <map>
#include <set>

#include <apps/openmw/mwbase/luamanager.hpp>
#include <apps/openmw/mwbase/windowmanager.hpp>
#include <components/lua/collector.hpp>
#include <components/lua/color.hpp>
#include <components/lua/inputactions.hpp>
#include <components/lua/luastate.hpp>
#include <components/lua/scripttracker.hpp>
#include <components/lua/storage.hpp>
#include <components/lua_ui/resources.hpp>
#include <components/vitals/figure.hpp>

#include "engineevents.hpp"
#include "globalscripts.hpp"
#include "loadscripts.hpp"
#include "localscripts.hpp"
#include "luaevents.hpp"
#include "menuscripts.hpp"
#include "object.hpp"
#include "objectlists.hpp"

namespace Disk {
class FileSystem;
}

namespace Vitals {
class Board;
}

namespace Debug {
class FrameStats;
}

namespace MWLua {
// \brief LuaManager is the central interface through which the engine invokes lua scripts.
//
// This class implements the interface defined in MWBase::LuaManager.
// In addition to the interface, this class exposes lower level interaction between the engine
// and the lua world.
class LuaManager : public MWBase::LuaManager {
public:
    LuaManager(
        Disk::FileSystem& disk,
        Vitals::Board& board,
        const VFS::Manager* vfs,
        const std::filesystem::path& libsDir
    );
    LuaManager(const LuaManager&) = delete;
    ~LuaManager() override;
    LuaManager& operator=(const LuaManager&) = delete;

    // Called by engine.cpp as part of content file loading
    void initPreLoad();
    void contentFilesLoaded() override;
    void initPostLoad();

    void loadPermanentStorage(const std::filesystem::path& userConfigPath);
    void savePermanentStorage(const std::filesystem::path& userConfigPath) override;

    // \brief Executes lua handlers. Defaults to running in parallel with OSG Cull.
    //
    // The OSG Cull is expensive enough that we have "free" time to
    // execute Lua by running it in parallel. The Cull also does
    // not modify the game state, meaning we can safely read state from Lua
    // despite the concurrency. Only modifying the parts of the game state
    // that affect the scene graph is forbidden. Such modifications must
    // be queued for execution in synchronizedUpdate().
    // The parallelism can be turned off in the settings.
    void update();

    // \brief Performs one incremental garbage collection step (`LuaUtil::Collector`).
    //
    // Returns true if there is no more to collect for now. Touches the Lua state:
    // never run concurrently with anything else that does.
    bool gcStep(std::int32_t kilobytes) { return mCollector.step(kilobytes); }

    // \brief Executes latency-critical and scene graph related Lua logic.
    //
    // Called by engine.cpp from the main thread between InputManager and MechanicsManager updates.
    // Can use the scene graph and applies the actions queued during update()
    void synchronizedUpdate();

    // Normally it is called by `synchronizedUpdate` every frame.
    // Additionally must be called before making a save to ensure that there are no pending delayed
    // actions and the world is in a consistent state.
    void applyDelayedActions() override;

    // Available everywhere through the MWBase::LuaManager interface.
    // LuaManager queues these events and propagates to scripts on the next `update` call.
    void newGameStarted() override;
    void gameLoaded() override;
    void gameEnded() override;
    void noGame() override;
    void objectAddedToScene(const MWWorld::Ptr& ptr) override;
    void objectRemovedFromScene(const MWWorld::Ptr& ptr) override;
    void inputEvent(const InputEvent& event) override;

    void itemConsumed(const MWWorld::Ptr& consumable, const MWWorld::Ptr& actor) override {
        mEngineEvents.addToQueue(EngineEvents::OnConsume{ .mActor = getId(actor), .mConsumable = getId(consumable) });
    }

    void objectActivated(const MWWorld::Ptr& object, const MWWorld::Ptr& actor) override {
        mEngineEvents.addToQueue(EngineEvents::OnActivate{ .mActor = getId(actor), .mObject = getId(object) });
    }

    void useItem(const MWWorld::Ptr& object, const MWWorld::Ptr& actor, bool force) override;
    void objectDropped(
        const MWWorld::Ptr& object,
        const MWWorld::Ptr& actor,
        const osg::Vec3f& position,
        const osg::Quat& rotation
    ) override;
    void objectPlaced(
        const MWWorld::Ptr& object,
        const MWWorld::Ptr& actor,
        const osg::Vec3f& position,
        const osg::Quat& rotation
    ) override;
    void animationTextKey(const MWWorld::Ptr& actor, const std::string& key) override;
    void playAnimation(
        const MWWorld::Ptr& actor,
        const std::string& groupname,
        const MWRender::AnimPriority& priority,
        std::int32_t blendMask,
        bool autodisable,
        float speedmult,
        std::string_view start,
        std::string_view stop,
        float startpoint,
        std::uint32_t loops,
        bool loopfallback
    ) override;
    void animationEnded(
        const MWWorld::Ptr& actor,
        std::string_view groupname,
        float time,
        float completion,
        std::string_view startKey,
        std::string_view stopKey
    ) override;
    void skillUse(const MWWorld::Ptr& actor, ESM::RefId skillId, std::int32_t useType, float scale) override;
    void skillLevelUp(const MWWorld::Ptr& actor, ESM::RefId skillId, std::string_view source) override;
    void jailTimeServed(const MWWorld::Ptr& actor, std::int32_t days) override;
    void onHit(
        const MWWorld::Ptr& attacker,
        const MWWorld::Ptr& victim,
        const MWWorld::Ptr& weapon,
        const MWWorld::Ptr& ammo,
        std::int32_t attackType,
        float attackStrength,
        float attackWindUp,
        float damage,
        bool isHealth,
        const osg::Vec3f& hitPos,
        bool successful,
        MWMechanics::DamageSourceType sourceType
    ) override;

    void exteriorCreated(MWWorld::CellStore& cell) override {
        mEngineEvents.addToQueue(EngineEvents::OnNewExterior{ cell });
    }

    void objectTeleported(const MWWorld::Ptr& ptr) override;
    void questUpdated(const ESM::RefId& questId, std::int32_t stage) override;
    void uiModeChanged(const MWWorld::Ptr& arg) override;
    void viewportResized(std::int32_t width, std::int32_t height) override;
    void fontSizeChanged(std::int32_t size) override;
    void actorDied(const MWWorld::Ptr& actor) override;
    void onDialogueResponse(const MWWorld::Ptr& actor, const ESM::DialInfo& info, const ESM::Dialogue& record) override;
    void applyMagicEffects(
        ESM::RefId id,
        const MWWorld::Ptr& caster,
        ESM::RefNum item,
        const MWWorld::Ptr& target,
        const std::vector<ESM::IndexedENAMstruct>& effects,
        bool ignoreReflect,
        bool ignoreSpellAbsorption,
        bool stackable,
        bool isReflect
    ) override;
    void magicProjectileHit(
        ESM::RefId spellId,
        const MWWorld::Ptr& caster,
        ESM::RefNum item,
        const MWWorld::Ptr& victim,
        const osg::Vec3f& position,
        const osg::Vec3f& normal
    ) override;

    MWBase::LuaManager::ActorControls* getActorControls(const MWWorld::Ptr&) const override;

    void clear() override; // should be called before loading game or starting a new game to reset internal state.
    void setupPlayer(const MWWorld::Ptr& ptr) override; // Should be called once after each "clear".

    // Used only in Lua bindings
    void addCustomLocalScript(const MWWorld::Ptr&, std::int32_t scriptId, std::string_view initData);

    void addUIMessage(std::string_view message, MWGui::ShowInDialogueMode mode = MWGui::ShowInDialogueMode_IfPossible) {
        mUIMessages.emplace_back(message, mode);
    }

    void addInGameConsoleMessage(const std::string& msg, const LuaUtil::Color& color) {
        mInGameConsoleMessages.push_back({ msg, color });
    }

    // Some changes to the game world can not be done from the scripting thread (because it runs in parallel with
    // OSG Cull), so we need to queue it and apply from the main thread.
    void addAction(std::function<void()> action, std::string_view name = {});
    void addTeleportPlayerAction(std::function<void()> action);

    // Saving
    void write(ESM::ESMWriter& writer, Loading::Listener& progress) override;
    void saveLocalScripts(const MWWorld::Ptr& ptr, ESM::LuaScripts& data) override;

    // Loading from a save
    void readRecord(ESM::ESMReader& reader, std::uint32_t type) override;
    void loadLocalScripts(const MWWorld::Ptr& ptr, const ESM::LuaScripts& data) override;

    void setContentFileMapping(const std::map<std::int32_t, std::int32_t>& mapping) override {
        mContentFileMapping = mapping;
    }

    // At the end of the next `synchronizedUpdate` drops script cache and reloads all scripts.
    // Calls `onSave` and `onLoad` for every script.
    void reloadAllScripts() override { mReloadAllScriptsRequested = true; }

    void seedRandom(std::uint32_t seed) override { mLua.seedRandom(seed); }

    void handleConsoleCommand(
        const std::string& consoleMode,
        const std::string& command,
        const MWWorld::Ptr& selectedPtr
    ) override;

    // Used to call Lua callbacks from C++
    void queueCallback(LuaUtil::Callback callback, sol::main_object arg) {
        mQueuedCallbacks.push_back({ .mCallback = std::move(callback), .mArg = std::move(arg) });
    }

    // Wraps Lua callback into an std::function.
    // NOTE: Resulted function is not thread safe. Can not be used while LuaManager::update() or
    //       any other Lua-related function is running.
    template <class Arg>
    std::function<void(Arg)> wrapLuaCallback(const LuaUtil::Callback& c) {
        return [this, c](Arg arg) {
            this->queueCallback(c, sol::main_object(this->mLua.unsafeState(), sol::in_place, arg));
        };
    }

    LuaUi::ResourceManager* uiResourceManager() { return &mUiResourceManager; }

    bool isProcessingInputEvents() const { return mProcessingInputEvents; }

    void reportStats(std::uint32_t frameNumber, Debug::FrameStats& stats) const;
    std::string formatResourceUsageStats() const override;

    LuaUtil::InputAction::Registry& inputActions() { return mInputActions; }

    LuaUtil::InputTrigger::Registry& inputTriggers() { return mInputTriggers; }

    void sendLocalEvent(
        const MWWorld::Ptr& target,
        const std::string& name,
        const std::optional<sol::table>& data = std::nullopt
    );

    bool isSynchronizedUpdateRunning() const { return mRunningSynchronizedUpdates; }

private:
    void initConfiguration(bool reload);
    LocalScripts* createLocalScripts(
        const MWWorld::Ptr& ptr,
        std::optional<LuaUtil::ScriptIdsWithInitializationData> autoStartConf = std::nullopt
    );
    void reloadAllScriptsImpl();
    void synchronizedUpdateUnsafe();

    bool mInitialized = false;
    bool mGlobalScriptsStarted = false;
    bool mProcessingInputEvents = false;
    bool mApplyingDelayedActions = false;
    bool mNewGameStarted = false;
    bool mReloadAllScriptsRequested = false;
    bool mRunningSynchronizedUpdates = false;
    Disk::FileSystem& mDisk;
    LuaUtil::ScriptsConfiguration mConfiguration;
    LuaUtil::LuaState mLua;
    LuaUtil::Collector mCollector{ *mLua.unsafeState() };
    Vitals::Figure mMemoryFigure;
    LuaUi::ResourceManager mUiResourceManager;
    std::map<std::string, sol::object> mLocalPackages;
    std::map<std::string, sol::object> mPlayerPackages;

    LoadScripts mLoadScripts{ &mLua };
    MenuScripts mMenuScripts{ &mLua };
    GlobalScripts mGlobalScripts{ &mLua };
    // Walked four times a frame, inserted into rarely, so a sorted vector beats a set here.
    // Sorted by container address; a duplicate would dispatch its handlers twice.
    std::vector<LuaUtil::ScriptsContainerWeakPtr> mActiveLocalScripts;
    std::vector<LuaUtil::ScriptsContainerWeakPtr> mQueuedAutoStartedScripts;
    ObjectLists mObjectLists;

    MWWorld::Ptr mPlayer;

    LuaEvents mLuaEvents{ mGlobalScripts, mMenuScripts };
    EngineEvents mEngineEvents{ mGlobalScripts };
    std::vector<MWBase::LuaManager::InputEvent> mInputEvents;
    std::vector<MWBase::LuaManager::InputEvent> mMenuInputEvents;

    std::unique_ptr<LuaUtil::UserdataSerializer> mGlobalSerializer;
    std::unique_ptr<LuaUtil::UserdataSerializer> mLocalSerializer;

    std::map<std::int32_t, std::int32_t> mContentFileMapping;
    std::unique_ptr<LuaUtil::UserdataSerializer> mGlobalLoader;
    std::unique_ptr<LuaUtil::UserdataSerializer> mLocalLoader;

    struct CallbackWithData {
        LuaUtil::Callback mCallback;
        sol::main_object mArg;
    };

    std::vector<CallbackWithData> mQueuedCallbacks;

    // Queued actions that should be done in main thread. Processed by applyQueuedChanges().
    class DelayedAction {
    public:
        DelayedAction(LuaUtil::LuaState* state, std::function<void()> fn, std::string_view name);
        void apply() const;

    private:
        std::string mCallerTraceback;
        std::function<void()> mFn;
        std::string mName;
    };

    std::vector<DelayedAction> mActionQueue;
    std::optional<DelayedAction> mTeleportPlayerAction;
    std::vector<std::pair<std::string, MWGui::ShowInDialogueMode>> mUIMessages;
    std::vector<std::pair<std::string, LuaUtil::Color>> mInGameConsoleMessages;
    std::optional<ObjectId> mDelayedUiModeChangedArg;

    LuaUtil::LuaStorage mGlobalStorage;
    LuaUtil::LuaStorage mPlayerStorage;

    LuaUtil::InputAction::Registry mInputActions;
    LuaUtil::InputTrigger::Registry mInputTriggers;

    LuaUtil::ScriptTracker mScriptTracker;
};

} // namespace MWLua
