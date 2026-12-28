#include "cameradriver.hpp"

#include <algorithm>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <format>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <apps/openmw/mwbase/environment.hpp>
#include <apps/openmw/mwbase/world.hpp>
#include <apps/openmw/mwrender/camera.hpp>
#include <apps/openmw/mwrender/renderer.hpp>
#include <apps/openmw/mwrender/renderingmanager.hpp>
#include <apps/openmw/mwrender/vismask.hpp>
#include <apps/openmw/mwworld/cell.hpp>
#include <apps/openmw/mwworld/cellstore.hpp>
#include <apps/openmw/mwworld/datetimemanager.hpp>
#include <apps/openmw/mwworld/esmstore.hpp>
#include <apps/openmw/mwworld/globals.hpp>
#include <apps/openmw/mwworld/ptr.hpp>
#include <apps/openmw/mwworld/timestamp.hpp>
#include <apps/rtxtool/model/benchrun.hpp>
#include <apps/rtxtool/model/cameratrack.hpp>
#include <apps/rtxtool/model/skycrossing.hpp>
#include <components/crashcatcher/crash.hpp>
#include <components/debug/debuglog.hpp>
#include <components/esm/position.hpp>
#include <components/esm3/loadregn.hpp>
#include <components/fallback/fallback.hpp>
#include <components/misc/worldposition.hpp>
#include <components/rtx/world/weather.hpp>

namespace RtxTool
{
    void CameraDriver::begin(const Stop& stop, const float ownTimeScale)
    {
        assert(ownTimeScale > 0.0f && "a session that started under a stopped clock has no speed of its own");
        *this = CameraDriver{};
        mOwnTimeScale = ownTimeScale;
        beginSky(stop);

        if (stop.mSchedule.mFreeCamera || !stop.mPlace.mStand.mEye.has_value())
        {
            // **A window's picture is its body's own camera**, and the stager stood the body's feet
            // where the eye goes and let the ground take it: the eye stood a head's height over
            // wherever the feet landed. The body is put under the eye over the frames that follow.
            if (stop.mSchedule.mFreeCamera && stop.mPlace.mStand.mEye.has_value())
                mSettling = *stop.mPlace.mStand.mEye;
            standWhereThePlayerIs();
            return;
        }

        if (stop.mSchedule.getTrack() != nullptr)
        {
            const MWWorld::TimeStamp now = MWBase::Environment::get().getWorld()->getTimeStamp();
            mClockFrom = now.getDay() * 24.0 + static_cast<double>(now.getHour());
            mFacing = stop.mPlace.mStand.getRotation();
        }

        standAt(*stop.mPlace.mStand.mEye, stop.mPlace.mStand.getLook());
        aim(stop);
    }

    void CameraDriver::step(const Stop& stop, const std::optional<std::uint32_t> measured, const float seconds)
    {
        if (mSettling.has_value())
            settleBody();

        if (stop.mSchedule.getTrack() != nullptr)
        {
            const TrackPose pose = stop.mSchedule.getTrack()->pose(measured.value_or(0u));

            mFlown = pose.mEye;
            mFacing = pose.mRotation;
            if (!throughArms(stop))
                moveBodyTo(pose.mEye);

            holdSky(pose.mWeather, pose.mNextWeather, pose.mCrossed);

            // **The world runs the clock to the track's hour, at the pace that reaches it on this frame**: the
            // engine advances it a step after this, as a player's game runs under a script's `timescale`. An advance
            // of the host's own beside the engine's held one was heard as a jump on every frame, and the renderer
            // dropped its histories on each. Forward only, which keeps the day, the month and the days passed in
            // step with the hour, as the moons read them. A stop that names its clock's pace has set it already
            // (`Schedule::mClockTimes`), and the frames ahead of the measured ones hold it (`holdsGameClock`).
            if (measured.has_value() && !stop.mSchedule.mClockTimes.has_value())
            {
                MWBase::World& world = *MWBase::Environment::get().getWorld();
                const MWWorld::TimeStamp now = world.getTimeStamp();
                const double behind
                    = mClockFrom + pose.mHoursOn - (now.getDay() * 24.0 + static_cast<double>(now.getHour()));
                world.setGlobalFloat(MWWorld::Globals::sTimeScale,
                    static_cast<float>(std::max(0.0, behind) * 3600.0 / static_cast<double>(seconds)));
            }
            return;
        }

        // The route runs over the measured frames and not the warm-up ahead of them, which would start the
        // measurement partway along. The first measured frame stands where the route starts and each after it
        // one step on, so a route sized for `frames - 1` steps (`Stand::approachFrom`) arrives on the last
        // frame, the one `noise --strafe` judges.
        if (measured.has_value())
        {
            if (stop.mSchedule.getRoute() != nullptr && *measured > 0)
            {
                fly(*stop.mSchedule.getRoute(), seconds);
                if (!throughArms(stop))
                    moveBodyTo(mFlown);
            }

            turnWeather(stop, seconds);
        }

        // Every frame, warm-up included, as the world ran its own crossings: the turn's first one
        // begins at the stop's first frame.
        crossSky(stop, seconds);
    }

    void CameraDriver::turnSkyBy(const Stop& stop, const std::int32_t steps, const bool atOnce)
    {
        if (stop.mSchedule.getTrack() != nullptr)
        {
            Log(Debug::Info) << "Ray tracing session: a take's keys hold its sky";
            return;
        }

        MWBase::World& world = *MWBase::Environment::get().getWorld();
        const ESM::RefId region = world.getPlayerPtr().getCell()->getCell()->getRegion();
        const ESM::Region* const record
            = region.empty() ? nullptr : MWBase::Environment::get().getESMStore()->get<ESM::Region>().search(region);
        if (record == nullptr)
        {
            Log(Debug::Info) << "Ray tracing session: no sky here";
            return;
        }

        std::vector<Rtx::Weather> rolled;
        for (std::size_t at = 0; at < Rtx::sWeatherCount; ++at)
            if (const auto weather = static_cast<Rtx::Weather>(at); chanceOf(*record, weather) > 0)
                rolled.push_back(weather);

        if (rolled.empty())
        {
            Log(Debug::Info) << "Ray tracing session: the region rolls no weather";
            return;
        }

        SkyCrossing& sky = takeSky();
        const std::size_t at = sky.stepAmong(rolled, steps);
        const Rtx::Weather chosen = rolled[at];

        const bool stopped = !(world.getTimeManager()->getGameTimeScale() > 0.0f);
        if (atOnce || stopped)
            sky.settle(chosen);
        else
            sky.ask(chosen);
        mDelta = transitionDeltaOf(chosen);

        const std::string_view how = atOnce ? "at once" : stopped ? "at once under the stopped clock" : "arriving";
        Log(Debug::Info) << std::format("Ray tracing session: {} {}, {} of {} the region rolls, {}%",
            Rtx::nameOf(chosen), how, at + 1, rolled.size(), chanceOf(*record, chosen));
    }

    void CameraDriver::beginSky(const Stop& stop)
    {
        const std::optional<Rtx::Weather>& named = stop.mPlace.mSky.mWeather;
        const std::vector<Rtx::Weather>& through = stop.mSchedule.mTurnThrough;
        if (!named.has_value() && through.empty())
            return;

        // Held from the stop's first frame where it names a weather, and not left to the world: the world
        // drops the ask at a session's first stop (its first update runs out every region's weather before it
        // knows the player's region, and its next rolls the region's own), and rolls the region's again once
        // its hours between changes run out, in the middle of a stop.
        mSky = named.has_value() ? SkyCrossing(*named, *named, 0.0f) : skyOfTheWorld();

        if (!through.empty())
            mSky->ask(through.front());
    }

    void CameraDriver::crossSky(const Stop& stop, const float seconds)
    {
        if (!mSky.has_value())
            return;

        // **Seconds of the simulation's clock, as the world runs its own crossings, and at the
        // game clock's speed**: a sky the clock runs eight times as fast crosses eight times as
        // fast, and one it stopped stands. A turn crosses in `sTurnSeconds` of world whatever the
        // clock does, because its asks come on the same schedule.
        const MWWorld::DateTimeManager& clock = *MWBase::Environment::get().getWorld()->getTimeManager();
        const float simulated = seconds * clock.getSimulationTimeScale();
        mSky->advance(stop.mSchedule.mTurnThrough.empty()
                ? SkyCrossing::shareOf(simulated, mDelta, clock.getGameTimeScale(), mOwnTimeScale)
                : simulated / sTurnSeconds);

        holdSky(mSky->getWeather(), mSky->getNextWeather(), mSky->getCrossed());
    }

    void CameraDriver::holdSky(const Rtx::Weather weather, const Rtx::Weather next, const float crossed)
    {
        MWBase::Environment::get().getWorld()->holdWeather(ESM::Weather::indexToRefId(Rtx::scriptIdOf(weather)),
            ESM::Weather::indexToRefId(Rtx::scriptIdOf(next)), crossed);
    }

    SkyCrossing& CameraDriver::takeSky()
    {
        if (!mSky.has_value())
            mSky = skyOfTheWorld();

        return *mSky;
    }

    SkyCrossing CameraDriver::skyOfTheWorld()
    {
        const MWBase::World& world = *MWBase::Environment::get().getWorld();
        const std::optional<Rtx::Weather> current = Rtx::weatherOfScriptId(world.getCurrentWeatherScriptId());
        Crash::contract(current.has_value(), "the world stands under a weather past the ten");
        const std::optional<Rtx::Weather> next = Rtx::weatherOfScriptId(world.getNextWeatherScriptId());

        // The factor the world counts down from one, so what has crossed counts up.
        return SkyCrossing(*current, next.value_or(*current), std::max(1.0f - world.getWeatherTransition(), 0.0f));
    }

    float CameraDriver::transitionDeltaOf(const Rtx::Weather weather)
    {
        // What the world reads for the same weather (`MWWorld::Weather::mTransitionDelta`).
        return Fallback::Map::getFloat(std::format("Weather_{}_Transition_Delta", Rtx::nameOf(weather)));
    }

    std::int32_t CameraDriver::chanceOf(const ESM::Region& region, const Rtx::Weather weather)
    {
        const auto found = region.mData.mProbabilities.find(ESM::Weather::indexToRefId(Rtx::scriptIdOf(weather)));
        return found != region.mData.mProbabilities.end() ? found->second : 0;
    }

    void CameraDriver::fly(const Route& route, const float step)
    {
        // **Measured from `mFlown` and never from the player**, which says why.
        osg::Vec3d along = route.mTo - mFlown;
        const double left = along.length();
        if (left <= 0.0)
        {
            mArrived = true;
            return;
        }

        along.normalize();

        // Off the frame index and not the clock, as the world is stepped: a camera advanced by how long the
        // last frame took crosses its boundaries somewhere else on every machine. The height is the line's
        // between the two ends. The step that lands on the end arrives there exactly: a test of the distance
        // left made before the move found the end a step late, and the frame after was measured standing still.
        const double stride = double{ route.mSpeed } * double{ step };
        if (stride >= left)
        {
            mFlown = route.mTo;
            mArrived = true;
        }
        else
            mFlown += along * stride;
    }

    void CameraDriver::turnWeather(const Stop& stop, const float step)
    {
        const std::vector<Rtx::Weather>& through = stop.mSchedule.mTurnThrough;
        if (through.size() < 2)
            return;

        // **How often a run that turns its sky asks for the next weather, by frames of world**: off
        // the frame index rather than the clock, so the same frame stands under the same sky on
        // every machine. The crossing takes the same `sTurnSeconds` (`crossSky`), so every ask is a
        // crossing and every crossing swaps.
        mTurned += step / sTurnSeconds;
        if (mTurned < 1.0f)
            return;

        mTurned = 0.0f;
        mTurnedTo = (mTurnedTo + 1) % through.size();
        mSky->ask(through[mTurnedTo]);
    }

    void CameraDriver::aim(const Stop& stop)
    {
        showInView(MWRender::Mask_Lighting, stop.mPlace.mStand.mLamps);

        // The body is hidden from a camera this stands inside it, through the seam's view mask both renderers
        // read: a stop flies the player to its route's point so cells load around it and stands the camera
        // on the same coordinates, and would trace a boot thirteen units from the eye. A free camera is the
        // player's own again, and an armed stop sees through the body's own eye, which shows the arms alone.
        if (stop.mSchedule.mFreeCamera)
            showInView(MWRender::Mask_Player, true);
        if (stop.mSchedule.mFreeCamera || !stop.mPlace.mStand.mEye.has_value())
            return;

        const osg::Vec3f rotation = facingOf(stop);
        if (throughArms(stop))
        {
            showInView(MWRender::Mask_Player, true);
            aimThroughBody(mFlown, rotation);
            return;
        }

        showInView(MWRender::Mask_Player, false);
        aimCamera(mFlown, rotation);
    }

    osg::Vec3f CameraDriver::facingOf(const Stop& stop) const
    {
        if (stop.mSchedule.getTrack() != nullptr)
            return mFacing;

        const Route* const route = stop.mSchedule.getRoute();
        const Misc::WorldPosition look = route != nullptr ? route->mLookTo : mFlown + (mFromLook - mFrom);
        return Stand{ .mCell = {}, .mEye = mFlown, .mLook = look }.getRotation();
    }

    bool CameraDriver::throughArms(const Stop& stop)
    {
        return !stop.mPlace.mStand.mArms.empty() && !stop.mSchedule.mFreeCamera && stop.mPlace.mStand.mEye.has_value();
    }

    float CameraDriver::getTravelled(const Route& route) const
    {
        const double whole = (route.mTo - mFrom).length();
        return whole > 0.0 ? static_cast<float>(std::clamp((mFlown - mFrom).length() / whole, 0.0, 1.0)) : 1.0f;
    }

    void CameraDriver::standAt(const Misc::WorldPosition& eye, const Misc::WorldPosition& look)
    {
        mFrom = eye;
        mFromLook = look;
        mFlown = eye;
    }

    void CameraDriver::standWhereThePlayerIs()
    {
        // The reference lives in the cell store rather than in the `Ptr`, which is what the named
        // player says: the position outlives the handle it was reached through.
        const MWWorld::Ptr player = MWBase::Environment::get().getWorld()->getPlayerPtr();
        const ESM::Position& stood = player.getRefData().getPosition();

        const Misc::WorldPosition eye = player.getRefData().getWorldPosition();
        standAt(eye, eye + osg::Vec3d(Stand::forwardOf(stood.asRotationVec3())));
    }

    void CameraDriver::settleBody()
    {
        // Measured off the camera and moved by the difference, because the camera is the body's own and
        // follows it an update behind. The first-person eye over the feet is the head's and turns with the
        // body's facing: at the pier the first correction lifts the eye 162 units and leaves it five aside,
        // and the second puts it on the stop's eye to the bit. Ended where it is exact or a correction brought
        // it no closer, as then something else (in a window, the player) is moving the body.
        MWBase::World& world = *MWBase::Environment::get().getWorld();
        const osg::Vec3f off(*mSettling - Misc::WorldPosition(world.getRenderingManager()->getCamera()->getPosition()));
        const float left = off.length2();
        if (left == 0.0f || !(left < mSettleLeft))
        {
            mSettling.reset();
            return;
        }

        mSettleLeft = left;
        world.moveObjectBy(world.getPlayerPtr(), off, true);
    }

    void CameraDriver::moveBodyTo(const Misc::WorldPosition& eye)
    {
        MWBase::World& world = *MWBase::Environment::get().getWorld();
        const MWWorld::Ptr player = world.getPlayerPtr();

        // **`moveObjectBy` and not `moveObject`, because the player is an actor.** The actor's
        // position lives in the physics world as well, and a move that writes only the world's
        // copy is written back over it on the next step. **From the body's place and not its record's**,
        // whose float stands up to half a step of its grid off it: an offset taken from the record leaves the
        // body creeping about the eye by that much.
        world.moveObjectBy(player, eye - player.getRefData().getWorldPosition(), true);
    }

    void CameraDriver::showInView(const std::uint32_t classes, const bool shown)
    {
        MWRender::Renderer& renderer = MWBase::Environment::get().getWorld()->getRenderingManager()->getRenderer();
        const std::uint32_t mask = renderer.getViewMask();
        const std::uint32_t wanted = shown ? mask | classes : mask & ~classes;
        if (wanted != mask)
            renderer.setViewMask(wanted);
    }

    void CameraDriver::aimCamera(const Misc::WorldPosition& eye, const osg::Vec3f& rotation)
    {
        MWRender::Camera* camera = MWBase::Environment::get().getWorld()->getRenderingManager()->getCamera();

        // **A static camera and not the player's own.** Nothing tracks the body, nothing rotates
        // to its facing and nothing casts a ray to keep the eye out of a wall, which is what a view
        // file's coordinates mean. It does not hold on its own, for the reason `aim` gives.
        camera->setMode(MWRender::Camera::Mode::Static);
        camera->setStaticPosition(eye.fromOrigin());

        // The body's rotation, negated into the camera's own angles the way
        // `Camera::rotateCameraToTrackingPtr` negates a tracked body's.
        camera->setPitch(-rotation.x(), true);
        camera->setYaw(-rotation.z(), true);
    }

    void CameraDriver::aimThroughBody(const Misc::WorldPosition& eye, const osg::Vec3f& rotation)
    {
        MWBase::World& world = *MWBase::Environment::get().getWorld();
        MWRender::Camera* camera = world.getRenderingManager()->getCamera();
        const MWWorld::Ptr player = world.getPlayerPtr();

        // **Forced, because the draw is not an animation the view change may wait out**: the body
        // was built drawn (`arm`, `stager.cpp`), and a change asked for unforced while an upper-body
        // animation plays is queued behind it.
        camera->setMode(MWRender::Camera::Mode::FirstPerson, true);

        // The body turned and not only the eye, because a first-person camera follows the body's
        // facing and the arms its pitch.
        world.rotateObject(player, rotation);
        camera->setPitch(-rotation.x(), true);
        camera->setYaw(-rotation.z(), true);

        // **Moved by how far the eye stands off, as `settleBody` moves a window's**, since the eye is
        // the head's and follows the body an update behind; on every frame and not until it is
        // exact, because a route or a track moves where it has to stand. The first frame of a stop
        // reads the eye the last stop left, and the second stands it.
        const osg::Vec3f off(eye - Misc::WorldPosition(camera->getPosition()));
        if (off.length2() > 0.0f)
            world.moveObjectBy(player, off, true);
    }
}
