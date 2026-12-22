#include "frameworld.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cassert>
#include <cmath>
#include <cstddef>
#include <cstdint>

#include <osg/Vec2d>
#include <osg/Vec3d>

#include <components/misc/worldposition.hpp>
#include <components/rtx/shaders/look.h>
#include <components/rtx/shaders/scene.h>
#include <components/rtx/shaders/sky.h>

#include "fogbuilder.hpp"

namespace Rtx
{
    void FogDrift::advance(const osg::Vec2f& heading, const float wind, const double seconds)
    {
        if (mLastSeconds.has_value())
        {
            assert(seconds >= *mLastSeconds && "the clock the air is carried by ran backwards");
            mCarried
                += osg::Vec2d(heading) * (static_cast<double>(wind * Shaders::FOG_GALE) * (seconds - *mLastSeconds));
        }

        mLastSeconds = seconds;
    }

    void FogDrift::hold(const osg::Vec2d& carried, const double seconds)
    {
        mCarried = carried;
        mLastSeconds = seconds;
    }

    osg::Vec2f splitSeconds(const double seconds)
    {
        const auto high = static_cast<float>(seconds);
        return osg::Vec2f(high, static_cast<float>(seconds - static_cast<double>(high)));
    }

    std::array<osg::Vec3f, Shaders::FOG_SCALES> fogOffsets(
        const osg::Vec2d& carried, const double skySeconds, const SceneOrigin& origin)
    {
        const Misc::WorldPosition from = origin.getWorld();

        // The shader's own turns, and its tiles stepped as `fogShape` steps them.
        const std::array<osg::Vec3f, Shaders::FOG_SCALES> churns{ Shaders::FOG_CHURN_COARSE, Shaders::FOG_CHURN_MIDDLE,
            Shaders::FOG_CHURN_FINE };
        const std::array<osg::Vec2f, Shaders::FOG_SCALES> turns{ osg::Vec2f(1.0f, 0.0f), Shaders::FOG_TURN_MIDDLE,
            Shaders::FOG_TURN_FINE };

        std::array<osg::Vec3f, Shaders::FOG_SCALES> offsets{};
        float tile = Shaders::FOG_TILE;
        for (std::size_t scale = 0; scale < offsets.size(); ++scale)
        {
            if (scale > 0)
                tile /= Shaders::FOG_LACUNARITY;

            // **The air is read from upwind, so the drift goes in with its sign turned**: a bank sits at a
            // fixed coordinate, so sampling further upwind as the clock runs carries it past. Turned as the
            // scale's read is, because the shader turns the position the drift was taken off. **From the
            // scene's origin**, which the shader's position is taken about.
            const double c = turns[scale].x();
            const double s = turns[scale].y();
            const osg::Vec2d upwind = osg::Vec2d(from.x(), from.y()) - carried;
            const osg::Vec3d churn(churns[scale]);
            const osg::Vec3d moved(c * upwind.x() - s * upwind.y() + churn.x() * skySeconds,
                s * upwind.x() + c * upwind.y() + churn.y() * skySeconds, churn.z() * skySeconds);

            const auto wide = double{ tile };
            offsets[scale]
                = osg::Vec3f(partOfTile(moved.x() / wide), partOfTile(moved.y() / wide), partOfTile(moved.z() / wide));
        }

        return offsets;
    }

    WorldOptions describeWorld(const WorldReading& reading, const SkyContent& sky, FogDrift& drift,
        const SceneOrigin& origin, Shaders::VisibilityConstants& constants)
    {
        const Misc::WorldPosition from = origin.getWorld();

        const Daylight& day = reading.mDaylight;

        // **The day's gain on the whole sky at once, before anything is derived from it**, so the sky's
        // budget, the fog's colour and the deck's light all follow from lifted terms (`DAYLIGHT_GAIN`).
        const float gain = day.mLight.mDaylightGain;

        Skylight light = day.mLight;
        light.mSun.mIrradiance *= gain;
        light.mSunAloft.mIrradiance *= gain;
        light.mAmbient *= gain;
        light.mSurfaceAmbient *= gain;
        light.mWaterAmbient *= gain;

        const osg::Vec3f horizon = day.mSkyHorizon * gain;
        const osg::Vec3f zenith = day.mSkyZenith * gain;

        std::array<MoonPlacement, 2> moons = reading.mMoons;
        for (MoonPlacement& moon : moons)
            moon.mIrradiance *= gain;

        Shaders::StarField stars
            = reading.mOutdoors ? describeStars(day.mStarFade, reading.mGlare, reading.mStarRoll, sky) : noStars();
        stars.mFade *= gain;
        stars.mGlow *= gain;

        const SkyBudget budget = reading.mOutdoors
            ? skyBudget(horizon, zenith, sky.mAtmosphere.mZenithShare, stars.mGlow, light.mAmbient)
            : SkyBudget{};

        Fog air = day.mFog;
        air.mColour *= gain;
        if (reading.mOutdoors)
            air.mColour = fogColour(budget.mMean, air.mColour);

        constants.mSun = Shaders::sunSource(light.mSun.mPosition, light.mSun.mIrradiance);
        constants.mSunDiscColour = light.mSun.mDiscColour;
        constants.mAmbient = light.mAmbient;
        constants.mSurfaceAmbient = light.mSurfaceAmbient;
        constants.mWaterAmbient = light.mWaterAmbient;
        constants.mAmbientFromSky = reading.mOutdoors ? 1.0f : 0.0f;
        constants.mDaylightGain = gain;

        constants.mSkyHorizon = horizon;
        constants.mSkyZenith = zenith;
        constants.mSkyRamp = sky.mAtmosphere.mRamp;
        constants.mSkyDrawn = reading.mSkyDrawn ? 1u : 0u;
        constants.mSkyFill = budget.mFill;

        constants.mStars = stars;

        // A moon is a light as well as a disc, and both stop at the door: the weather system stops
        // reporting once the player steps inside, so what it last said would still stand in the room's
        // frame and light through every seam of the shell.
        constants.mClouds = noDeck();
        for (Shaders::SkyPatch& patch : constants.mSkyPatches)
            patch = noPatch();
        for (Shaders::MoonDisc& moon : constants.mMoons)
            moon = describeMoon(MoonPlacement{}, constants.mSun.mDirection);

        if (reading.mOutdoors)
        {
            constants.mClouds = describeClouds(reading.mClouds, deckLight(light.mSunAloft, budget.mMean, moons), sky);
            constants.mClouds.mGlow = day.mCloudGlow * gain;
            constants.mClouds.mAnchor = osg::Vec2f(partOfTile(from.x() * double{ constants.mClouds.mPerTile.x() }),
                partOfTile(from.y() * double{ constants.mClouds.mPerTile.y() }));

            describePatches(reading.mStarRoll, sky, constants.mSkyPatches);

            for (std::size_t moon = 0; moon < moons.size(); ++moon)
                constants.mMoons[moon] = describeMoon(moons[moon], constants.mSun.mDirection);
        }

        constants.mFogColour = air.mColour;
        constants.mFogExtinction = air.mExtinction;
        constants.mFogUniform = air.mUniform;
        constants.mFogLift = air.mLift;

        // On the deck's own heading, because there is one wind over a landscape. Swapped, because
        // `mBearing` is the cosine and sine of the rotation from north, which for a unit `(x, y)` is
        // `(y, x)`. Integrated, not multiplied by the clock (`FogDrift`).
        const osg::Vec2f heading(constants.mClouds.mBearing.y(), constants.mClouds.mBearing.x());
        drift.advance(heading, air.mWind, reading.mSkySeconds);
        const std::array<osg::Vec3f, Shaders::FOG_SCALES> offsets
            = fogOffsets(drift.get(), reading.mSkySeconds, origin);
        std::copy(offsets.begin(), offsets.end(), constants.mFogOffsets);

        constants.mFogEdge = air.mEdge;

        // The same hair the water's own placement is dropped by, so the shader's water level and the
        // surface stay one number.
        constants.mWaterLevel = reading.mWaterLevel - Shaders::WATER_TIE_BREAK;
        constants.mWaterScatter = reading.mWaterScatter;
        constants.mWaterTime = splitSeconds(reading.mSeconds);
        constants.mRainOnWater = reading.mRainOnWater;

        // Whole cells as an integer, which a tile's worth of them is exactly, and the rest as its part of one.
        const osg::Vec2d ringCells(
            from.x() / double{ Shaders::RAIN_RING_CELL }, from.y() / double{ Shaders::RAIN_RING_CELL });
        const osg::Vec2d wholeCells(std::floor(ringCells.x()), std::floor(ringCells.y()));
        constants.mRainRingCells
            = Shaders::uvec2(std::bit_cast<std::uint32_t>(static_cast<std::int32_t>(wholeCells.x())),
                std::bit_cast<std::uint32_t>(static_cast<std::int32_t>(wholeCells.y())));
        constants.mRainRingPart = osg::Vec2f(partOfTile(ringCells.x()), partOfTile(ringCells.y()));
        constants.mShelterHeight = reading.mShelterHeight;
        constants.mNightEye = reading.mNightEye;

        return WorldOptions{
            .mExposureBias = light.mExposureBias, .mGlare = reading.mSunGlare, .mWaterSeconds = reading.mSeconds
        };
    }
}
