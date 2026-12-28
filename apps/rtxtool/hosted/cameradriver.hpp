#pragma once

#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <string>

#include <osg/Vec3f>

#include <apps/rtxtool/model/skycrossing.hpp>
#include <components/misc/worldposition.hpp>
#include <components/rtx/world/weather.hpp>

namespace ESM
{
    struct Region;
}

namespace RtxTool
{
    struct Route;
    struct Stop;

    /// Moves the camera through a stop, frame by frame: where a route has flown to, where a film's
    /// track stands the eye, the clock and the sky, the sky a turn or the keys cross, and the aim
    /// that holds the camera there. What the world is put in once, at the stop's start, is
    /// `Staging`'s; this starts where that leaves the player.
    ///
    /// The sky is the world's until a turn or a key takes it, and from then until the stop ends it is this
    /// one's (`SkyCrossing`), handed to the world whole on every frame: the world then rolls no weather of
    /// its own, which at a fast clock it did every few seconds over what was asked for. A take's track
    /// holds its own sky.
    class CameraDriver
    {
    public:
        /// Starts `stop`'s camera where the stager left the player: at the stop's eye, facing its look,
        /// or where the player stands where the stop names no eye or hands the camera to the player.
        /// A track's clock runs from the game's time now. Aims the camera, because a frame drawn
        /// before the first `aim` would be drawn from wherever the last stop left it.
        ///
        /// `ownTimeScale` is the game's own clock speed: the `timescale` the session started at,
        /// which a sky crosses at its own pace under and a track's clock counts its seconds in.
        void begin(const Stop& stop, float ownTimeScale);

        /// Moves one frame of `stop`, the `measured`th of its measured frames or one of its warm-up
        /// where that is nothing (`Measurer::getMeasuredIndex`): a track stands its eye, clock and
        /// sky at every frame, the warm-up at its first; a turning sky moves over the measured
        /// frames alone, and a route between them, `seconds` of world a frame.
        void step(const Stop& stop, std::optional<std::uint32_t> measured, float seconds);

        /// Steps the sky `steps` weathers on from the last one asked for, or back where negative,
        /// among the weathers the player's region rolls, and says where it went. From what the sky
        /// shows now (`SkyCrossing::ask`), at the weather's own `Transition_Delta` and the clock's
        /// speed; or at once, where `atOnce` asks or the clock is stopped. Nothing under a take's
        /// track, or where the player stands under no region's sky.
        void turnSkyBy(const Stop& stop, std::int32_t steps, bool atOnce);

        /// Puts the camera where the stop stands this frame, and points it where the stop asked. Every frame,
        /// because `omw/camera/camera.lua`'s `onActive` forces third person and a stop's teleport reactivates
        /// the player: aimed once, every view drew from a camera 192 units behind the body
        /// (`Check::CameraStands`). A standing stop and a heading route are one case; nothing where the stop
        /// named no camera or gave it to the player. An armed stop stands the body's own first-person eye
        /// there (`aimThroughBody`).
        void aim(const Stop& stop);

        /// Whether the route has reached the destination it named. What ends a routed stop: the
        /// frames past arrival stand where the route ended and measure nothing the route was flown
        /// for, so `--seconds` is the ceiling a route that never arrives runs to.
        bool hasArrived() const { return mArrived; }

        /// How much of `route`'s line has been flown, nought to one, and one for a line of no
        /// length: a run that ended short measured a shorter journey than its name says.
        float getTravelled(const Route& route) const;

    private:
        /// Puts the route where it starts, the one place all three are set.
        void standAt(const Misc::WorldPosition& eye, const Misc::WorldPosition& look);

        /// Puts the camera where the player stands, facing the way they face: what a stop that names
        /// no camera falls back to, and what a free-camera stop starts from.
        void standWhereThePlayerIs();

        /// Flies the eye along `route` by one frame's worth of `step` seconds.
        void fly(const Route& route, float step);

        /// Asks for the next weather of `through` where one frame of `step` seconds brings a turn's
        /// time round.
        void turnWeather(const Stop& stop, float step);

        /// Takes the sky for a stop that names a weather or turns it, from the stop's first frame,
        /// and asks for the turn's first weather where it turns.
        void beginSky(const Stop& stop);

        /// Moves the taken sky on by one frame of `seconds` and hands it to the world, where it is
        /// taken.
        void crossSky(const Stop& stop, float seconds);

        /// Hands the world the sky whole for this frame (`MWBase::World::holdWeather`), as
        /// `SkyCrossing` numbers its weathers.
        static void holdSky(Rtx::Weather weather, Rtx::Weather next, float crossed);

        /// The sky this holds, taken from the world where it holds none yet.
        SkyCrossing& takeSky();

        /// What the world's sky is doing now.
        static SkyCrossing skyOfTheWorld();

        /// How much of a crossing into `weather` the world runs a second, at the game's own clock.
        static float transitionDeltaOf(Rtx::Weather weather);

        /// The chance `region` rolls `weather` at, in per cent, and nought where it names none.
        static std::int32_t chanceOf(const ESM::Region& region, Rtx::Weather weather);

        /// Puts the player's body at `eye`, where a route or a track has the camera this frame, to the float the
        /// game holds a body's place in: the body is there for its cells to load, and the camera stands on `eye`.
        static void moveBodyTo(const Misc::WorldPosition& eye);

        /// Moves the body by however far its camera stands from `mSettling`, once a frame, until it
        /// stands there.
        void settleBody();

        /// Stands the game's camera at `eye` facing `rotation`, `Stand::getRotation`'s angles, for
        /// as long as nothing else moves it.
        static void aimCamera(const Misc::WorldPosition& eye, const osg::Vec3f& rotation);

        /// The way the eye faces this frame: a track's own facing, or toward the look a route or a
        /// stand names from where the eye has flown.
        osg::Vec3f facingOf(const Stop& stop) const;

        /// Whether `stop` is seen through the body's own first-person eye, its weapon drawn
        /// (`Stand::mArms`): a stop that names an eye and does not hand the camera to the player.
        static bool throughArms(const Stop& stop);

        /// Stands the body's first-person eye at `eye`, facing `rotation`, `Stand::getRotation`'s
        /// angles: the camera the player's own, and the body moved under it.
        static void aimThroughBody(const Misc::WorldPosition& eye, const osg::Vec3f& rotation);

        /// Whether the eye's view mask keeps `classes` in the picture: the player's own body, and the
        /// lamps (`Stand::mLamps`).
        static void showInView(std::uint32_t classes, bool shown);

        /// Where the eye stood when the stop began, which a route flies from.
        Misc::WorldPosition mFrom;
        Misc::WorldPosition mFromLook;

        /// Where the route has flown to: the route's own place and not the player's, because
        /// gravity steps the actor between frames and a step taken from where it landed compounds
        /// the fall. **In doubles**, so the camera stood on it is not stepped by a float's grid far from the
        /// world's origin (`Stand::mEye`).
        Misc::WorldPosition mFlown;

        /// Which way a track faces this frame, as `TrackPose::mRotation`.
        osg::Vec3f mFacing;

        /// The game's clock at a track's first frame, in hours since the game began: what the
        /// track's hours run on from.
        double mClockFrom = 0.0;

        /// The `timescale` the session started at: `begin`'s.
        float mOwnTimeScale = 0.0f;

        /// Where a window's own camera has to come to stand, while the body is still being put
        /// under it, and how far off it stood at the last correction, squared: `settleBody`.
        std::optional<Misc::WorldPosition> mSettling;
        float mSettleLeft = std::numeric_limits<float>::infinity();

        bool mArrived = false;

        /// Which weather the turn is on, and how far into the time before it asks for the next.
        std::size_t mTurnedTo = 0;
        float mTurned = 0.0f;

        /// The sky once a named weather, a turn or a key took it, and nothing while it is the
        /// world's.
        std::optional<SkyCrossing> mSky;

        /// How much of a crossing the keys' last weather takes a second at the game's own clock:
        /// its `Transition_Delta`, read once a press rather than once a frame.
        float mDelta = 0.0f;
    };
}
