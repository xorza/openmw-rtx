#include "framedescriber.hpp"

#include <cassert>
#include <span>

#include <components/sceneutil/lightmanager.hpp>

#include "fogmanager.hpp"
#include "simulationfacts.hpp"

namespace MWRender
{
    WorldState FrameDescriber::describeWorld(const FrameSources& sources, const FramePlace& place) const
    {
        // **Off the light and the toggles, and nothing recorded twice.** The sun light is the one
        // copy of what the four setters wrote, and what the weather settled is the weather
        // manager's, handed beside this.
        WorldState described;
        described.mSunLightPosition = sources.mSun.getPosition();
        described.mSunColour = sources.mSun.getDiffuse();
        described.mAmbientColour = sources.mSun.getAmbient();
        described.mAmbientBeforeNightEye = sources.mAmbientBeforeNightEye;
        described.mNightEye = sources.mSun.getAmbient() - sources.mAmbientBeforeNightEye;
        described.mSunVisibility = mSunVisibility;
        described.mSkyShown = mSkyShown;
        described.mMoonRed = mMoonRed;

        // **The place is the one the frame stands in**, handed in: the player's cell for a frame drawn, and for a wait
        // the cell its change arrived in, whatever the scene has moved yet. The weather system stops the moment the
        // player steps inside, so everything it settled for the sky is the last outdoor hour's, bar the sun
        // `configureAmbient` pointed.
        described.mLocation = place.mLocation;
        described.mRoom = place.mRoom;

        described.mWater = mWater;
        described.mUnderwater = mWater.isUnderwater(sources.mEyePosition.z());
        described.mAir
            = { sources.mFog.getFogColor(false), sources.mFog.getFogStart(false), sources.mFog.getFogEnd(false) };
        described.mWaterFog
            = { sources.mFog.getFogColor(true), sources.mFog.getFogStart(true), sources.mFog.getFogEnd(true) };

        const SimulationFacts& simulation = sources.mSimulation;
        described.mPlayerPosition = simulation.mPlayerPosition;
        described.mGameHour = simulation.mGameHour;
        described.mNightDayMode = simulation.mNightDayMode;
        described.mGameTime = simulation.mGameTime;
        described.mTimeScale = simulation.mTimeScale;
        described.mWeatherId = simulation.mWeatherId;
        described.mNextWeatherId = simulation.mNextWeatherId;
        described.mWeatherTransition = simulation.mWeatherTransition;
        described.mWindSpeed = simulation.mWindSpeed;

        return described;
    }

    const SceneFrame& FrameDescriber::make(const FrameSources& sources, const FramePlace& place, const Stepped& stepped)
    {
        mWorld = describeWorld(sources, place);
        mEye = sources.mEye;
        mEye.mProjectionMatrix = mProjection;
        mEye.mProjectionShift = mProjectionShift;

        mFrame.emplace(SceneFrame{
            .mScene = sources.mScene,
            .mWhen = sources.mWhen,
            .mSky = sources.mSimulation.mSky,
            .mPrecipitation = sources.mPrecipitation,
            .mWorld = mWorld,
            .mEye = mEye,
            .mTerrain = sources.mTerrain,
            .mObjectStorage = sources.mObjectStorage,
            .mDeltaTime = stepped.mDeltaTime,
            .mPaused = stepped.mPaused,
            .mJumped = stepped.mJumped,
            .mRings = stepped.mRings,
        });
        return *mFrame;
    }

    const SceneFrame& FrameDescriber::describeWith(const FrameSources& sources, const std::span<const WaterRing> rings)
    {
        const SceneFrame& frame = make(sources, sources.mSimulation.mPlayerPlace,
            Stepped{ .mDeltaTime = mDeltaTime, .mPaused = mPaused, .mJumped = mJumped, .mRings = rings });

        // **A frame no update stepped stood still.** The engine updates the world only while a game
        // runs, and describes every frame: the main menu's kept the last step it was handed, or
        // none and "not paused", and the rasterizer's water stepped its ripples for a player with
        // no cell, which upstream never updates there.
        mDeltaTime = 0.f;
        mPaused = true;

        mDescribed = true;
        return frame;
    }

    const SceneFrame& FrameDescriber::describeStill(const FrameSources& sources, const FramePlace& destination)
    {
        assert(!mDescribed && "a still frame described while the frame described spans the jumps");
        return make(sources, destination, Stepped{});
    }

    const SceneFrame& FrameDescriber::get() const
    {
        assert(mFrame.has_value() && "a frame is described before it is drawn");
        return *mFrame;
    }
}
