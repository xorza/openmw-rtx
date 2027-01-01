#pragma once

#include <cstdint>
#include <filesystem>
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include <apps/openmw/mwbase/luamanager.hpp>
#include <apps/openmw/mwmechanics/damagesourcetype.hpp>
#include <apps/openmw/mwrender/animationpriority.hpp>
#include <apps/openmw/mwworld/ptr.hpp>
#include <components/esm/refid.hpp>
#include <components/esm3/refnum.hpp>

namespace MWLua::Testing {
/// The Lua side of a game that has no scripts: it is told what happens and does nothing.
class QuietLua final : public MWBase::LuaManager {
public:
    void contentFilesLoaded() override {}

    void newGameStarted() override {}

    void gameLoaded() override {}

    void gameEnded() override {}

    void noGame() override {}

    void objectAddedToScene(const MWWorld::Ptr&) override {}

    void objectRemovedFromScene(const MWWorld::Ptr&) override {}

    void objectTeleported(const MWWorld::Ptr&) override {}

    void itemConsumed(const MWWorld::Ptr&, const MWWorld::Ptr&) override {}

    void objectDropped(const MWWorld::Ptr&, const MWWorld::Ptr&, const osg::Vec3f&, const osg::Quat&) override {}

    void objectPlaced(const MWWorld::Ptr&, const MWWorld::Ptr&, const osg::Vec3f&, const osg::Quat&) override {}

    void objectActivated(const MWWorld::Ptr&, const MWWorld::Ptr&) override {}

    void useItem(const MWWorld::Ptr&, const MWWorld::Ptr&, bool) override {}

    void animationTextKey(const MWWorld::Ptr&, const std::string&) override {}

    void playAnimation(
        const MWWorld::Ptr&,
        const std::string&,
        const MWRender::AnimPriority&,
        std::int32_t,
        bool,
        float,
        std::string_view,
        std::string_view,
        float,
        std::uint32_t,
        bool
    ) override {}

    void animationEnded(
        const MWWorld::Ptr&,
        std::string_view,
        float,
        float,
        std::string_view,
        std::string_view
    ) override {}

    void jailTimeServed(const MWWorld::Ptr&, std::int32_t) override {}

    void skillLevelUp(const MWWorld::Ptr&, ESM::RefId, std::string_view) override {}

    void skillUse(const MWWorld::Ptr&, ESM::RefId, std::int32_t, float) override {}

    void onHit(
        const MWWorld::Ptr&,
        const MWWorld::Ptr&,
        const MWWorld::Ptr&,
        const MWWorld::Ptr&,
        std::int32_t,
        float,
        float,
        float,
        bool,
        const osg::Vec3f&,
        bool,
        MWMechanics::DamageSourceType
    ) override {}

    void exteriorCreated(MWWorld::CellStore&) override {}

    void actorDied(const MWWorld::Ptr&) override {}

    void onDialogueResponse(const MWWorld::Ptr&, const ESM::DialInfo&, const ESM::Dialogue&) override {}

    void questUpdated(const ESM::RefId&, std::int32_t) override {}

    void uiModeChanged(const MWWorld::Ptr&) override {}

    void viewportResized(std::int32_t, std::int32_t) override {}

    void fontSizeChanged(std::int32_t) override {}

    void savePermanentStorage(const std::filesystem::path&) override {}

    void applyMagicEffects(
        ESM::RefId,
        const MWWorld::Ptr&,
        ESM::RefNum,
        const MWWorld::Ptr&,
        const std::vector<ESM::IndexedENAMstruct>&,
        bool,
        bool,
        bool,
        bool
    ) override {}

    void magicProjectileHit(
        ESM::RefId,
        const MWWorld::Ptr&,
        ESM::RefNum,
        const MWWorld::Ptr&,
        const osg::Vec3f&,
        const osg::Vec3f&
    ) override {}

    void inputEvent(const InputEvent&) override {}

    ActorControls* getActorControls(const MWWorld::Ptr&) const override { return nullptr; }

    void clear() override {}

    void setupPlayer(const MWWorld::Ptr&) override {}

    void write(ESM::ESMWriter&, Loading::Listener&) override {}

    void saveLocalScripts(const MWWorld::Ptr&, ESM::LuaScripts&) override {}

    void applyDelayedActions() override {}

    void readRecord(ESM::ESMReader&, std::uint32_t) override {}

    void loadLocalScripts(const MWWorld::Ptr&, const ESM::LuaScripts&) override {}

    void setContentFileMapping(const std::map<std::int32_t, std::int32_t>&) override {}

    void reloadAllScripts() override {}

    void seedRandom(std::uint32_t) override {}

    void handleConsoleCommand(const std::string&, const std::string&, const MWWorld::Ptr&) override {}

    std::string formatResourceUsageStats() const override { return {}; }
};
} // namespace MWLua::Testing
