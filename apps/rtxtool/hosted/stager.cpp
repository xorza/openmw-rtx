#include "stager.hpp"

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <format>
#include <optional>
#include <string>
#include <string_view>

#include <osg/Vec3f>

#include <apps/openmw/mwbase/environment.hpp>
#include <apps/openmw/mwbase/inputmanager.hpp>
#include <apps/openmw/mwbase/luamanager.hpp>
#include <apps/openmw/mwbase/windowmanager.hpp>
#include <apps/openmw/mwbase/world.hpp>
#include <apps/openmw/mwmechanics/creaturestats.hpp>
#include <apps/openmw/mwmechanics/drawstate.hpp>
#include <apps/openmw/mwmechanics/magiceffects.hpp>
#include <apps/openmw/mwmechanics/npcstats.hpp>
#include <apps/openmw/mwmechanics/stat.hpp>
#include <apps/openmw/mwrender/renderingmanager.hpp>
#include <apps/openmw/mwworld/cell.hpp>
#include <apps/openmw/mwworld/cellstore.hpp>
#include <apps/openmw/mwworld/class.hpp>
#include <apps/openmw/mwworld/containerstore.hpp>
#include <apps/openmw/mwworld/datetimemanager.hpp>
#include <apps/openmw/mwworld/esmstore.hpp>
#include <apps/openmw/mwworld/globals.hpp>
#include <apps/openmw/mwworld/inventorystore.hpp>
#include <apps/openmw/mwworld/ptr.hpp>
#include <apps/rtxtool/model/benchrun.hpp>
#include <components/crashcatcher/crashinstall.hpp>
#include <components/detournavigator/navigator.hpp>
#include <components/detournavigator/waitconditiontype.hpp>
#include <components/esm/attr.hpp>
#include <components/esm/position.hpp>
#include <components/esm/refid.hpp>
#include <components/esm3/loadglob.hpp>
#include <components/esm3/loadmgef.hpp>
#include <components/esm3/loadregn.hpp>
#include <components/esm3/loadskil.hpp>
#include <components/esm3/loadweap.hpp>
#include <components/misc/rng.hpp>
#include <components/misc/worldposition.hpp>
#include <components/rtx/world/weather.hpp>

namespace RtxTool
{
    namespace
    {
        /// The pause tag `Staging::stage` holds a stop's world under while it arrives (`Staging::releaseHold`).
        constexpr std::string_view sHold = "rtxtool: the stop's world arriving";

        /// One thing that pauses the world: a script's tag by its name, or one of the game's own reasons as a report
        /// names it.
        struct PauseReason
        {
            enum class Kind : std::uint8_t
            {
                Tag,
                Game,
            };

            Kind mKind;
            std::string_view mName;
        };

        /// Hands each thing that pauses the world beside the hold to `visit`, a tag as its name and the game's own
        /// reasons as what a report calls them, and stops where `visit` says it has seen enough. As
        /// `MWWorld::DateTimeManager::updateIsPaused` decides it, but the game's state, which a run never stands in.
        /// Nothing made, as the measurer asks on every frame of a wait.
        template <class Visit>
        void visitPauseReasons(Visit visit)
        {
            for (const std::string& tag : MWBase::Environment::get().getWorld()->getTimeManager()->getPausedTags())
                if (tag != sHold && !visit(PauseReason{ .mKind = PauseReason::Kind::Tag, .mName = tag }))
                    return;

            const MWBase::WindowManager& windows = *MWBase::Environment::get().getWindowManager();
            if (windows.isConsoleMode()
                && !visit(PauseReason{ .mKind = PauseReason::Kind::Game, .mName = "the console" }))
                return;
            if (windows.isInteractiveMessageBoxActive()
                && !visit(
                    PauseReason{ .mKind = PauseReason::Kind::Game, .mName = "a message box waiting for an answer" }))
                return;
            if (windows.isPostProcessorHudVisible())
                visit(PauseReason{ .mKind = PauseReason::Kind::Game, .mName = "the post-processing window" });
        }

        /// What every attribute and skill of a flown body is set to. Past the hundred the game
        /// levels toward, so nothing a stat gates is out of reach.
        constexpr float sBoostedStat = 255.0f;

        /// Speed alone, which is the one attribute a session feels. `Npc::getWalkSpeed` reads it
        /// as `fMinWalkSpeed` plus a hundredth of the walk range per point, which under vanilla's
        /// settings is a hundred units a second plus one per point: a walk of 2100, and a run of
        /// 4.3 times that with Athletics at the figure above.
        constexpr float sBoostedSpeed = 2000.0f;

        constexpr std::int32_t sBoostedLevel = 255;
        constexpr std::int32_t sBoostedGold = 10'000'000;

        /// Puts the sky under `weather` over the player's region, as `changeweather` would.
        void setWeather(MWBase::World& world, const Rtx::Weather weather)
        {
            world.changeWeather(world.getPlayerPtr().getCell()->getCell()->getRegion(),
                ESM::Weather::indexToRefId(Rtx::scriptIdOf(weather)));
        }

        /// Gives the player every attribute and skill at 255, a Speed of 2000, level 255 and ten
        /// million gold, through the calls the console's `setspeed`, `setlevel` and `additem` make.
        /// A body walking at Morrowind's pace crosses a cell in a minute.
        void boostPlayer()
        {
            const MWWorld::Ptr player = MWBase::Environment::get().getWorld()->getPlayerPtr();
            const MWWorld::ESMStore& store = *MWBase::Environment::get().getESMStore();
            MWMechanics::CreatureStats& creature = player.getClass().getCreatureStats(player);
            MWMechanics::NpcStats& npc = player.getClass().getNpcStats(player);

            // **The base, with the modifier and the damage cleared**, which is what `setattribute` does
            // and what leaves a fortify or a drain from the start of the game out of the figure.
            for (const ESM::Attribute& attribute : store.get<ESM::Attribute>())
            {
                MWMechanics::AttributeValue value = creature.getAttribute(attribute.mId);
                value.setBase(attribute.mId == ESM::Attribute::Speed ? sBoostedSpeed : sBoostedStat, true);
                creature.setAttribute(attribute.mId, value);
            }

            for (const ESM::Skill& skill : store.get<ESM::Skill>())
                npc.getSkill(skill.mId).setBase(sBoostedStat, true);

            creature.setLevel(sBoostedLevel);

            // Weightless, so no amount of it encumbers the body it is given to.
            player.getClass().getContainerStore(player).add(MWWorld::ContainerStore::sGoldId, sBoostedGold);
        }

        /// Gives the player `weapon`, the id of one the content holds, in the right hand and drawn,
        /// and says so where the content holds none of that id.
        Result<void, std::string> arm(MWBase::World& world, const std::string& weapon)
        {
            const ESM::RefId id = ESM::RefId::stringRefId(weapon);
            if (MWBase::Environment::get().getESMStore()->get<ESM::Weapon>().search(id) == nullptr)
                return Err{ "no weapon is called \"" + weapon + '"' };

            const MWWorld::Ptr player = world.getPlayerPtr();
            const MWWorld::ContainerStoreIterator given = player.getClass().getContainerStore(player).add(id, 1);
            player.getClass().getInventoryStore(player).equip(MWWorld::InventoryStore::Slot_CarriedRight, given);
            player.getClass().getCreatureStats(player).setDrawState(MWMechanics::DrawState::Weapon);

            // **The body built again, and so built drawn**: a controller starts with the weapon in hand
            // where the draw state says so (`CharacterController`'s constructor), and one told after it
            // started plays the draw over the next second, which a still stop's stopped clock never runs.
            world.renderPlayer();
            return {};
        }

        /// Stands the player's hands at `state`, so a stop after an armed one stands as every stop
        /// before it did. Nothing where they stand so already.
        void setHands(MWBase::World& world, const MWMechanics::DrawState state)
        {
            const MWWorld::Ptr player = world.getPlayerPtr();
            MWMechanics::CreatureStats& stats = player.getClass().getCreatureStats(player);
            if (stats.getDrawState() == state)
                return;

            // Built again for the reason `arm` is, so the stop opens on a body at rest and not partway
            // through putting its weapon away.
            stats.setDrawState(state);
            world.renderPlayer();
        }

        /// Turns the player's collision off, as `tcl` does.
        void turnCollisionOff(MWBase::World& world)
        {
            // **Toggled until it is off, because the call reports rather than sets.** `tcl` is the same
            // call, and a session that had already used it would otherwise turn collision back on.
            if (world.toggleCollisionMode())
                world.toggleCollisionMode();
        }

        /// Turns it on again, which drops the player onto the ground under them
        /// (`World::adjustPosition`).
        void turnCollisionOn(MWBase::World& world)
        {
            if (!world.toggleCollisionMode())
                world.toggleCollisionMode();
        }
    }

    Result<Staging::Hold, std::string> Staging::stage(const Stop& stop, const SessionRequest& request)
    {
        MWBase::World& world = *MWBase::Environment::get().getWorld();

        // The player goes first, because the ring is read around them and not around the eye: a camera in a cell
        // nobody stands in looks at ground the simulation never asked for.
        if (const CellAddress& cell = stop.mPlace.mStand.mCell; !cell.empty())
        {
            ESM::Position where{};
            const ESM::RefId found = cell.isExterior() ? world.findExteriorPosition(cell.getSpelling(), where)
                                                       : world.findInteriorPosition(cell.getSpelling(), where);
            if (found.empty())
                return Err{ std::format(
                    "no {} is called \"{}\"", cell.isExterior() ? "exterior" : "interior", cell.getSpelling()) };

            // Where the eye goes and not where the cell centres, where the stop says: the ring is the same either
            // way, and the body faces the look because a window is the player's own camera and that camera faces
            // what the body does.
            if (stop.mPlace.mStand.mEye.has_value())
            {
                // A change of cell takes a record's floats.
                const osg::Vec3f stood = stop.mPlace.mStand.mEye->narrowed();
                where.pos[0] = stood.x();
                where.pos[1] = stood.y();
                where.pos[2] = stood.z();

                const osg::Vec3f rotation = stop.mPlace.mStand.getRotation();
                where.rot[0] = rotation.x();
                where.rot[1] = rotation.y();
                where.rot[2] = rotation.z();
            }

            world.changeToCell(found, where, true);
        }
        else if (stop.mPlace.mStand.mEye.has_value())
        {
            // On the same floats as a change of cell stands it, so a stop's body stands in one place whichever
            // cell the stop before it left the player in.
            world.moveObject(
                world.getPlayerPtr(), Misc::WorldPosition(stop.mPlace.mStand.mEye->narrowed()), true, true);
            world.rotateObject(world.getPlayerPtr(), stop.mPlace.mStand.getRotation());
        }

        // Through the globals the console writes and not the clock's own setters, which are `MWWorld::World`'s
        // alone: `set gamehour to` and `set dayspassed to` are the same two calls, so a stop stands at an hour and
        // a day a player could have typed.
        if (stop.mPlace.mSky.mHour.has_value())
            world.setGlobalFloat(MWWorld::Globals::sGameHour, *stop.mPlace.mSky.mHour);

        // **The days passed and not the calendar's day of the month**, because the moons, the
        // window's note and the film's clock all read the days passed (`TimeStamp`), and `day` is the
        // date the calendar shows, clamped to at least one. The calendar is left as it stands.
        if (stop.mPlace.mSky.mDay.has_value())
            world.setGlobalInt(MWWorld::Globals::sDaysPassed, newGameDaysPassed() + *stop.mPlace.mSky.mDay);

        if (stop.mPlace.mSky.mWeather.has_value())
            setWeather(world, *stop.mPlace.mSky.mWeather);

        // **Settled rather than crossed into**, which is what the game does when a player sleeps:
        // a stop asked to stand under a sky stands under it from its first frame rather than four
        // seconds later. A run that turns its sky crosses from there (`CameraDriver::beginSky`).
        if (stop.mPlace.mSky.mHour.has_value() || stop.mPlace.mSky.mDay.has_value()
            || stop.mPlace.mSky.mWeather.has_value())
            world.advanceTime(0.0, false);

        // Seeded again here, where the stop's frames begin (`SessionRequest::mRandomSeed` says why the engine's
        // start seed is not enough). All four generators: the process's, the world's own (`AiWander`, `Combat`,
        // `CharacterController` and `WeatherManager` roll on `World::getPrng`), the scripts', which the engine
        // seeds from the clock (`cellhandlers.lua` counts and places the fish of a first-met exterior by it), and the
        // C library's, which OpenSceneGraph's particle placers draw from (`osgParticle::range::get_random`, behind
        // the box a NIF emitter places in). A stop that seeded fewer would stand its actors, strike its lightning
        // and place its sparks wherever every stop before it left that stream. After the move, whose new exteriors
        // the scripts hear on the next update.
        Misc::Rng::init(request.mRandomSeed);
        world.getPrng().seed(request.mRandomSeed);
        MWBase::Environment::get().getLuaManager()->seedRandom(request.mRandomSeed);
        std::srand(request.mRandomSeed);

        // Nothing a session does to the player may kill them: a route flies the body across the world at whatever
        // speed its view names and leaves it wherever the line ends, and a dead player ends the game
        // (`State_Ended` on the frame the route arrived, on `island-crossing`), which strands every stop after this
        // one. `tgm` is the same call, so a run stands where a player who typed it would.
        if (!world.getGodModeState())
            world.toggleGodMode();

        // **The effect's base, as `ModNightEye` sets it**, which no spell's expiry takes away:
        // `Player::update` turns the magnitude into the renderer's factor on every frame.
        const MWWorld::Ptr player = world.getPlayerPtr();
        MWMechanics::MagicEffects& effects = player.getClass().getCreatureStats(player).getMagicEffects();
        const MWMechanics::EffectKey nightEye(ESM::MagicEffect::NightEye);
        effects.modifyBase(nightEye, request.mNightEye - effects.getOrDefault(nightEye).getBase());

        MWBase::Environment::get().getWindowManager()->setHudVisibility(request.mHud);

        // The same switch the camera script reads (`Player.CONTROL_SWITCH.VanityMode`), so a
        // content script may still turn it either way.
        MWBase::Environment::get().getInputManager()->toggleControlSwitch("vanitymode", request.mVanity);

        if (!stop.mPlace.mStand.mArms.empty())
        {
            if (const Result<void, std::string> armed = arm(world, stop.mPlace.mStand.mArms); !armed.isOk())
                return Err{ armed.error() };
        }
        else
            setHands(world, request.mSpellHands ? MWMechanics::DrawState::Spell : MWMechanics::DrawState::Nothing);

        if (stop.mSchedule.mFreeCamera)
        {
            // The walls come off, because a view file names where a camera stands: half of them are inside a rock
            // or over the sea. Before `CameraDriver::begin` reads where the player stands, because turning
            // collision on calls `World::adjustPosition`, which drops the player onto the ground.
            turnCollisionOff(world);
            boostPlayer();
        }
        else if (stop.mPlace.mStand.mEye.has_value()
            && (stop.mSchedule.getTrack() != nullptr || !stop.mPlace.mStand.mArms.empty()))
        {
            // A take's body goes where its camera flies, through whatever is in the way, so the cells stream in
            // around the camera and not around a body stopped by a hill it flew over; and an armed body is held
            // under its eye (`CameraDriver::aim`), which gravity would pull out from under it.
            turnCollisionOff(world);
        }
        else if (!world.isActorCollisionEnabled(world.getPlayerPtr()))
        {
            // **And on again for a stop that walks the body**, which a stop before it took off: a
            // route flown through the hills it should be stopped by streams other cells.
            turnCollisionOn(world);
        }

        // The navmesh whole before the first frame: its tiles are built on a thread of their own, and an actor told
        // to go somewhere paths over the tiles there are when it asks, so a tile landing a frame earlier or later is
        // a different path from then on. Waited for here and not every frame, because a route's cells bring tiles
        // with them. No hang, as long as it takes: the wait is the stop's own, and the frame it holds up is drawn
        // after it.
        if (DetourNavigator::Navigator* navigator = world.getNavigator())
        {
            const Crash::HangPause waiting;
            navigator->wait(DetourNavigator::WaitConditionType::allJobsDone, nullptr);
        }

        // A stop is a discontinuity, and only a worldspace change says so on its own: a teleport from Balmora to
        // Vivec stays in one worldspace, so nothing tells the renderer its history describes somewhere else, and
        // the exposure adapts toward its measurement over seconds, so a room drawn after a noon exterior opens at
        // the exterior's brightness. The frame it costs is never measured: a stop measures from the frame after one
        // that drew the whole world.
        forgetHistory();

        // **The world is held after it has been moved and not before**, and last, so a stop passed over is never
        // held: it stays held until it stands whole, and a stop's own time begins on the frame after it
        // (`Session::beforeFrame` says why, `Hold` what each part of the hold is for).
        world.getTimeManager()->setSimulationTimeScale(0.0f);
        world.getTimeManager()->pause(sHold);
        const Hold hold{ .mScripts = world.getScriptsEnabled() };
        if (hold.mScripts)
            world.toggleScripts();
        return hold;
    }

    std::int32_t Staging::newGameDaysPassed()
    {
        const ESM::Global* global = MWBase::Environment::get().getESMStore()->get<ESM::Global>().find(
            ESM::RefId::stringRefId(MWWorld::Globals::sDaysPassed.getValue()));
        return global->mValue.getInteger();
    }

    void Staging::forgetHistory()
    {
        MWBase::Environment::get().getWorld()->getRenderingManager()->notifyWorldSpaceChanged();
    }

    void Staging::closeMenus()
    {
        // Popped and not cleared, because a pop is what tells the scripts the mode changed: the interface script
        // paused the world for the menu, and unpauses on that notice. The menus on the stack and no more, and never
        // until `isGuiMode` says no, which it also does for the console, the post-processing window and a message
        // box, which no pop closes. Only as many pops as there were menus, because a script told of a close may
        // open another, which the next frame closes: what stays is a pause the measurer reports.
        MWBase::WindowManager& windows = *MWBase::Environment::get().getWindowManager();
        for (std::size_t open = windows.getGuiModeStack().size(); open > 0 && !windows.getGuiModeStack().empty();
            --open)
            windows.popGuiMode(true);
    }

    void Staging::releaseHold(const Hold& hold)
    {
        MWBase::World& world = *MWBase::Environment::get().getWorld();
        world.getTimeManager()->unpause(sHold);
        if (hold.mScripts && !world.getScriptsEnabled())
            world.toggleScripts();
    }

    bool Staging::pausedBeyondHold()
    {
        bool paused = false;
        visitPauseReasons([&](const PauseReason&) {
            paused = true;
            return false;
        });
        return paused;
    }

    std::string Staging::describePause()
    {
        std::string why;
        visitPauseReasons([&](const PauseReason& reason) {
            if (!why.empty())
                why += ", ";
            why += reason.mKind == PauseReason::Kind::Tag ? std::format("the pause tag \"{}\"", reason.mName)
                                                          : std::string(reason.mName);
            return true;
        });
        return why.empty() ? std::string("no reason the game names") : why;
    }

}
