#include <cmath>
#include <cstdint>

#include <gtest/gtest.h>

#include <osg/Vec3f>
#include <osg/Vec4f>

#include <components/esm3/loadcell.hpp>
#include <components/rtx/image/colour.hpp>
#include <components/rtx/shaders/look.h>
#include <components/rtx/shaders/scene.h>
#include <components/rtx/shaders/sky.h>
#include <components/rtx/shaders/visibility.h>
#include <components/rtx/world/fogbuilder.hpp>
#include <components/rtx/world/skylight.hpp>
#include <components/rtx/world/weather.hpp>

namespace Rtx
{
    namespace
    {
        /// A night's deck is painted with the weather's fog and the content's flat lift over it, decoded, and
        /// a day's with nothing. A fog of 0.12 is lifted to 0.25, which decodes to
        /// `((0.25 + 0.055) / 1.055)^2.4` = 0.050876, and one past white is held at it.
        TEST(RtxSkylightTest, aNightsDeckIsPaintedAndADaysIsNot)
        {
            const osg::Vec4f fog(0.12f, 0.95f, 0.12f, 1.0f);
            const osg::Vec3f night = nightCloudGlow(fog, 0.0f);
            EXPECT_NEAR(night.x(), 0.050876f * Shaders::CLOUD_NIGHT_GLOW, 1.0e-5f);
            EXPECT_FLOAT_EQ(night.y(), Shaders::CLOUD_NIGHT_GLOW);
            EXPECT_EQ(night.z(), night.x());

            EXPECT_EQ(nightCloudGlow(fog, 0.75f), night * 0.25f) << "a dusk's fades as the sun comes to the layer";
            EXPECT_EQ(nightCloudGlow(fog, 1.0f), osg::Vec3f()) << "a day's deck was painted over its light";
        }

        /// A sun below the horizon is not a sun, in either term.
        ///
        /// **This is the one rule, and it is here so that a renderer cannot be written without it.**
        /// Every sun bug this file has seen was the same shape — the engine keeps five independent
        /// dials for one sun and its rasterizer never had to make two of them agree, so a tracer
        /// that carried them across got a light coming from one place, a disc drawn in another, and
        /// a shadow cast at an hour when nothing was drawn at all. `makeSkylight` is the only way to
        /// build one, and there is nothing it can be handed that says the incoherent thing.
        TEST(RtxSkylightTest, aSunBelowTheHorizonLightsNothingInEitherTerm)
        {
            const osg::Vec3f up(0.0f, 0.0f, 1.0f);
            const osg::Vec3f blue(0.05f, 0.12f, 0.44f); ///< what `Sun_Night_Color` decodes to
            const osg::Vec3f room(0.01f, 0.011f, 0.013f);

            const auto at = [&](float share) {
                return makeSkylight(
                    SkyReading{ .mSunPosition = up, .mSunShare = share, .mSunColour = blue, .mAmbient = room });
            };

            // **Nothing at all when there is no sun**, and it is the irradiance that says so, since
            // that is the one thing every use of the sun downstream is gated on.
            EXPECT_EQ(at(0.0f).mSun.mIrradiance, osg::Vec3f());

            // The whole of it when there is, on the shared sun-to-sky scale.
            EXPECT_EQ(at(1.0f).mSun.mIrradiance, blue * Rtx::Shaders::DAYLIGHT);

            // **And the fill is a dusk's, not a night's.** The sun's light with its direction taken
            // away is a thing only an hour with a sun in it has — so this is nothing at either end
            // and largest where the disc straddles the horizon.
            //
            // **The shape that suggests itself is `1 - share`, and it is largest where there is no sun.**
            // Morrowind leaves a blue in the sun's slot all night, and it is the original engine's
            // stand-in for moonlight; spread as an ambient it came to six times the night ambient the
            // weather itself records, flat and shadowless, on every surface. This renderer traces the
            // moons, so keeping it was the moon counted twice and a night that did not read as one.
            EXPECT_EQ(at(0.0f).mAmbient, room) << "a night's ambient is the weather's own";
            EXPECT_EQ(at(1.0f).mAmbient, room) << "and a day's is untouched";

            // Half set: `2 * 0.5 * 0.5` is a half of a quarter of the irradiance over pi.
            const osg::Vec3f half = blue * Rtx::Shaders::DAYLIGHT * (0.5f * 0.25f / Rtx::Shaders::PI);
            for (std::int32_t channel = 0; channel < 3; ++channel)
                EXPECT_NEAR(at(0.5f).mAmbient[channel], (room + half)[channel], 1e-6f);

            // And it only ever adds, at every share between the two ends.
            for (const float share : { 0.0f, 0.25f, 0.5f, 0.75f, 1.0f })
                for (std::int32_t channel = 0; channel < 3; ++channel)
                    EXPECT_GE(at(share).mAmbient[channel], room[channel]) << "at share " << share;

            // The position stays whatever it was, because a moon's crescent points at where the sun
            // would be and that is a different question from whether it is there.
            EXPECT_EQ(at(0.0f).mSun.mPosition, up);

            // A weather that hides the sun paints a paler disc, and says nothing about whether there
            // is one: the glare reaches only the colour.
            const Skylight overcast = makeSkylight(SkyReading{ .mSunPosition = up,
                .mSunShare = 1.0f,
                .mSunColour = blue,
                .mAmbient = room,
                .mDiscColour = osg::Vec3f(1.0f, 1.0f, 1.0f),
                .mGlare = 0.25f });
            EXPECT_EQ(overcast.mSun.mDiscColour, osg::Vec3f(0.25f, 0.25f, 0.25f));
            EXPECT_EQ(overcast.mSun.mIrradiance, blue * Rtx::Shaders::DAYLIGHT) << "and lights the same";

            // **The same weather read twice, at two shares.** A cloud deck stands above the ground's
            // horizon and keeps the sun after it has set down here, so it takes the same sun at its
            // own share — the same place, the same colour, and only the quantity apart.
            const Skylight dusk = makeSkylight(SkyReading{
                .mSunPosition = up, .mSunShare = 0.0f, .mSunShareAloft = 0.25f, .mSunColour = blue, .mAmbient = room });

            EXPECT_EQ(dusk.mSun.mIrradiance, osg::Vec3f()) << "the ground has lost it";
            EXPECT_EQ(dusk.mSunAloft.mIrradiance, blue * (0.25f * Rtx::Shaders::DAYLIGHT));
            EXPECT_EQ(dusk.mSunAloft.mPosition, dusk.mSun.mPosition);
            EXPECT_EQ(dusk.mSunAloft.mDiscColour, dusk.mSun.mDiscColour);

            // **And the ambient is the ground's alone.** What a layer above it keeps is that layer's
            // to spend; spreading it over the world as well would be the same light twice.
            EXPECT_EQ(dusk.mAmbient, room);

            // **The day's gain follows the ground's sun**: none at night, `DAYLIGHT_GAIN` in a full
            // day, and geometric between, so a half-risen sun has half the stops — the square root.
            // The terms above are without it, and the exposure's bias adapts to it in full: a gain
            // of ten takes `10^-0.25 = 0.5623` off a full day's bias.
            const float gain = Rtx::Shaders::DAYLIGHT_GAIN;
            EXPECT_EQ(at(0.0f).mDaylightGain, 1.0f) << "a night is not lifted";
            EXPECT_FLOAT_EQ(at(1.0f).mDaylightGain, gain);
            EXPECT_FLOAT_EQ(at(0.5f).mDaylightGain, std::sqrt(gain));
            EXPECT_NE(at(0.5f).mDaylightGain, at(0.25f).mDaylightGain) << "the share made no difference";
            EXPECT_EQ(dusk.mDaylightGain, 1.0f) << "the layer's sun lifted the ground's day";
            EXPECT_FLOAT_EQ(at(1.0f).mExposureBias,
                exposureBias(at(1.0f).mSun.mIrradiance, room) * std::pow(gain, Rtx::Shaders::EXPOSURE_ADAPTATION - 1.0f)
                    * std::exp2(Rtx::Shaders::EXPOSURE_LIT_STOPS));
            // A half share takes half the stops: `2^(-0.5 * 0.5)`, and `sqrt(gain)` for the gain.
            EXPECT_FLOAT_EQ(at(0.5f).mExposureBias,
                exposureBias(at(0.5f).mSun.mIrradiance, at(0.5f).mAmbient)
                    * std::pow(std::sqrt(gain), Rtx::Shaders::EXPOSURE_ADAPTATION - 1.0f)
                    * std::exp2(Rtx::Shaders::EXPOSURE_LIT_STOPS * 0.5f));
            EXPECT_EQ(at(0.0f).mExposureBias, exposureBias(osg::Vec3f(), room)) << "a night's bias is the hour's alone";
            EXPECT_EQ(at(0.5f).mSurfaceAmbient, at(0.5f).mAmbient) << "out of doors the surface's ambient is the sky";
            EXPECT_EQ(at(0.5f).mWaterAmbient, at(0.5f).mAmbient) << "and the water's";
        }

        /// The ten names, in the order a script id counts along.
        ///
        /// **This order is the engine's and not ours.** Each weather's position in
        /// `ESM::Weather::indexToRefId`'s table is the `mScriptId` the game later hands the
        /// renderer. A table of this renderer's own that drifted from it would put an ashstorm's
        /// sky over a rainstorm without anything failing to compile, so there is none.
        TEST(RtxSkylightTest, aWeatherNameIndexesTheOrderTheEngineRegistersThemIn)
        {
            EXPECT_EQ(weatherNamed("Clear"), Weather::Clear);
            EXPECT_EQ(weatherNamed("Cloudy"), Weather::Cloudy);
            EXPECT_EQ(weatherNamed("Foggy"), Weather::Foggy);
            EXPECT_EQ(weatherNamed("Overcast"), Weather::Overcast);
            EXPECT_EQ(weatherNamed("Rain"), Weather::Rain);
            EXPECT_EQ(weatherNamed("Thunderstorm"), Weather::Thunderstorm);
            EXPECT_EQ(weatherNamed("Ashstorm"), Weather::Ashstorm);
            EXPECT_EQ(weatherNamed("Blight"), Weather::Blight);
            EXPECT_EQ(weatherNamed("Snow"), Weather::Snow);
            EXPECT_EQ(weatherNamed("Blizzard"), Weather::Blizzard);

            EXPECT_FALSE(weatherNamed("Drizzle").has_value());

            // **Any case, as the game reads a weather's id**, and the name each weather spells is
            // `ESM::Weather`'s own, which is the one spelling a `Weather_<name>_*` key is made of.
            EXPECT_EQ(weatherNamed("clear"), Weather::Clear);
            EXPECT_EQ(weatherNamed("ASHSTORM"), Weather::Ashstorm);
            EXPECT_EQ(nameOf(Weather::Ashstorm), "Ashstorm");
            EXPECT_FALSE(weatherNamed("").has_value());

            // **A script id is the same count**, and one past the ten, or the game's "none", is none.
            EXPECT_EQ(weatherOfScriptId(scriptIdOf(Weather::Blight)), Weather::Blight);
            EXPECT_EQ(weatherOfScriptId(9), Weather::Blizzard);
            EXPECT_FALSE(weatherOfScriptId(10).has_value()) << "past the ten";
            EXPECT_FALSE(weatherOfScriptId(-1).has_value()) << "no weather arriving";
        }

        /// **The sun's cone is three degrees, and its limb is that angle's sine**, by the rule a
        /// moon's limb follows: `sin(3π / 180)` is 0.0523360, which the float angle 0.0523599 gives to
        /// within a step.
        TEST(RtxSkylightTest, theSunsShadowConeIsThreeDegreesAndItsLimbIsItsSine)
        {
            EXPECT_EQ(Rtx::Shaders::SUN_SHADOW_RADIUS, static_cast<float>(3.0 * 3.14159265358979 / 180.0));
            const float limb
                = Rtx::Shaders::sunSource(osg::Vec3f(0.0f, 0.0f, 1.0f), osg::Vec3f(1.0f, 1.0f, 1.0f)).mLimb;
            EXPECT_EQ(limb, std::sin(Rtx::Shaders::SUN_SHADOW_RADIUS));
            EXPECT_NEAR(limb, 0.0523360f, 1e-7f);
        }

        /// The hour holds an exposure back, and a noon does not.
        ///
        /// **The histogram cannot tell a midnight from a noon**, because it normalises whatever it
        /// is shown toward the key — so a renderer left to measure its own exposure has no night in
        /// it at any hour. The weather knows the hour absolutely, and this is what it says about it.
        TEST(RtxSkylightTest, theHourHoldsAnExposureBackAndANoonDoesNot)
        {
            // A full sun's worth of light is the hour the bias leaves alone, and anything past it is
            // held at one: an hour is allowed to darken a frame and never to open it.
            EXPECT_FLOAT_EQ(exposureBias(osg::Vec3f(8.0f, 8.0f, 8.0f), osg::Vec3f()), 1.0f);
            EXPECT_FLOAT_EQ(exposureBias(osg::Vec3f(80.0f, 80.0f, 80.0f), osg::Vec3f()), 1.0f);

            // A clear midnight: no sun at all, and the weather's own night ambient, which comes to
            // 0.0168 by luminance. `(0.0168 / 8)^0.314 = 0.14428`, which is the two stops and four
            // fifths the exponent comes to.
            EXPECT_NEAR(exposureBias(osg::Vec3f(), osg::Vec3f(0.0168f, 0.0168f, 0.0168f)), 0.14428f, 1e-4f);

            // And it only ever moves one way, so no hour is darker in the picture than a darker one.
            float darker = 0.0f;
            for (const float level : { 0.01f, 0.1f, 1.0f, 4.0f, 8.0f })
            {
                const float bias = exposureBias(osg::Vec3f(level, level, level), osg::Vec3f());
                EXPECT_GT(bias, darker) << "at a level of " << level;
                darker = bias;
            }
        }

        /// The air takes a body in the sky out as it goes down, and takes the blue out first.
        ///
        /// **Two published figures and nothing else.** Rayleigh optical depth at the three sRGB
        /// primaries is 0.0683, 0.0973 and 0.2213 — `0.008569 λ^-4` with its usual correction, at
        /// 600, 550 and 450 nanometres — and Kasten and Young's air mass runs from 0.9997 overhead
        /// to 37.92 at the horizon. The transmittance is `exp(-depth * mass)`, worked out below by
        /// hand.
        TEST(RtxSkylightTest, theAirTakesABodyOutAsItGoesDown)
        {
            // Overhead: one air mass, so the depths come through as they are. A ninth of the green
            // goes even there, which is the price a full moon at the zenith pays.
            const osg::Vec3f zenith = airTransmittance(1.0f);
            EXPECT_NEAR(zenith.x(), 0.9340f, 1e-4f);
            EXPECT_NEAR(zenith.y(), 0.9073f, 1e-4f);
            EXPECT_NEAR(zenith.z(), 0.8015f, 1e-4f);

            // Thirty degrees is 1.9943 air masses, which is where a moon is most of the way to
            // itself.
            const osg::Vec3f third = airTransmittance(0.5f);
            EXPECT_NEAR(third.x(), 0.8727f, 1e-4f);
            EXPECT_NEAR(third.y(), 0.8236f, 1e-4f);
            EXPECT_NEAR(third.z(), 0.6432f, 1e-4f);

            // The horizon is 37.92 of them, and blue does not survive it: three parts in ten
            // thousand against a thirteenth of the red.
            const osg::Vec3f edge = airTransmittance(0.0f);
            EXPECT_NEAR(edge.x(), 0.0750f, 1e-4f);
            EXPECT_NEAR(edge.y(), 0.0250f, 1e-4f);
            EXPECT_NEAR(edge.z(), 0.000226f, 1e-6f);

            // Below the horizon there is no slant path to measure, so it holds at the horizon's own
            // rather than taking a root of a negative angle.
            EXPECT_EQ(airTransmittance(-0.5f), edge);

            // And it only ever rises, which is what keeps a body from brightening as it sets.
            float below = 0.0f;
            for (std::int32_t step = 0; step <= 64; ++step)
            {
                const float carried = airTransmittance(static_cast<float>(step) / 64.0f).y();
                EXPECT_GT(carried, below) << "at a height of " << static_cast<float>(step) / 64.0f;
                below = carried;
            }
        }

        /// A night's sky lights with more than it is drawn with, and a day's does not.
        ///
        /// **Because Morrowind states the two in different places.** It lights a night by putting
        /// `Ambient_<weather>_Night_Color` on every surface and it draws that night by
        /// `Sky_<weather>_Night_Color`, and for a clear night the first is 0.0168 by luminance
        /// against the second's 0.0030. A renderer that lights the ground by tracing the sky is short
        /// by the difference, which is the whole of what this makes up.
        TEST(RtxSkylightTest, aNightsSkyLightsWithMoreThanItIsDrawnWith)
        {
            const auto grey = [](float value) { return osg::Vec3f(value, value, value); };
            // An atmosphere that shows a surface facing the sky three quarters of the zenith colour.
            constexpr float share = 0.75f;
            const auto filled = [&](float horizon, float zenith, float sheets, float ambient) {
                return skyBudget(grey(horizon), grey(zenith), share, grey(sheets), grey(ambient)).mFill.x();
            };

            // The gradient delivers what a uniform sky of `h / 4 + 3z / 4` would, so a horizon of
            // 0.3 under a zenith of 0.6 is worth 0.525 — and an ambient of 0.8 asks for the 0.275
            // that is left.
            EXPECT_NEAR(filled(0.3f, 0.6f, 0.0f, 0.8f), 0.275f, 1e-6f);

            // The zenith is worth three times the horizon, which is what makes those two different
            // skies: the same pair the other way up is worth 0.375 and leaves 0.425 to ask for.
            EXPECT_NEAR(filled(0.6f, 0.3f, 0.0f, 0.8f), 0.425f, 1e-6f);

            // The share is what weighs the two: none of the zenith is the horizon's 0.3 alone, and
            // all of it the zenith's 0.6.
            EXPECT_NEAR(skyBudget(grey(0.3f), grey(0.6f), 0.0f, grey(0.0f), grey(0.8f)).mFill.x(), 0.5f, 1e-6f);
            EXPECT_NEAR(skyBudget(grey(0.3f), grey(0.6f), 1.0f, grey(0.0f), grey(0.8f)).mFill.x(), 0.2f, 1e-6f);

            // A sky that already carries the ambient asks for nothing, and one that outruns it does
            // not ask for less than nothing.
            EXPECT_EQ(filled(0.5f, 0.5f, 0.0f, 0.5f), 0.0f);
            EXPECT_EQ(filled(0.9f, 0.9f, 0.0f, 0.2f), 0.0f);

            // **The night's own sheets come out of the same figure**, which is what keeps a night
            // where it was as one more layer starts lighting: 0.03 of the 0.275 above comes from the
            // stars instead of from the fill.
            EXPECT_NEAR(filled(0.3f, 0.6f, 0.03f, 0.8f), 0.245f, 1e-6f);
            EXPECT_EQ(filled(0.3f, 0.6f, 0.5f, 0.8f), 0.0f) << "and sheets that outrun it ask for nothing";

            // And it asks per channel: a red ambient over a grey sky fills the red alone rather than
            // lifting the whole of it.
            const SkyBudget tinted
                = skyBudget(grey(0.5f), grey(0.5f), share, osg::Vec3f(), osg::Vec3f(0.9f, 0.5f, 0.1f));
            EXPECT_NEAR(tinted.mFill.x(), 0.4f, 1e-6f);
            EXPECT_EQ(tinted.mFill.y(), 0.0f);
            EXPECT_EQ(tinted.mFill.z(), 0.0f);

            // **And the mean beside it is the whole of what the sky delivers**, fill and all — which
            // is what a cloud deck hangs under. The sky carries 0.5 by itself, so the red channel
            // reaches the 0.9 its ambient asks for and the other two stay at what the sky is.
            EXPECT_NEAR(tinted.mMean.x(), 0.9f, 1e-6f);
            EXPECT_NEAR(tinted.mMean.y(), 0.5f, 1e-6f);
            EXPECT_NEAR(tinted.mMean.z(), 0.5f, 1e-6f);
        }

        /// The sky settles its bias out of the terms it built, not the ones it was handed.
        ///
        /// **Which is the whole of what the statement order in `makeSkylight` carries.** A dusk has
        /// most of its light in the ambient rather than in the disc, and that share is put there by
        /// the spread — so a bias taken before it would hold a sunset back as though it were a
        /// night. `theHourHoldsAnExposureBackAndANoonDoesNot` is what the curve itself is pinned by.
        TEST(RtxSkylightTest, theSkySettlesItsBiasAfterTheDuskSpreadRatherThanBefore)
        {
            const osg::Vec3f recorded(0.05f, 0.05f, 0.05f);

            const Skylight dusk = makeSkylight(SkyReading{ .mSunPosition = osg::Vec3f(0.0f, 0.0f, 1.0f),
                .mSunShare = 0.5f,
                .mSunColour = osg::Vec3f(1.0f, 1.0f, 1.0f),
                .mAmbient = recorded });

            ASSERT_GT(dusk.mAmbient.x(), recorded.x()) << "the spread moved nothing, so the order decides nothing";

            // Adapted to the half-risen day's gain in full as well, which is the same factor either way.
            const float adapted = std::pow(dusk.mDaylightGain, Rtx::Shaders::EXPOSURE_ADAPTATION - 1.0f)
                * std::exp2(Rtx::Shaders::EXPOSURE_LIT_STOPS * 0.5f);
            EXPECT_FLOAT_EQ(dusk.mExposureBias, exposureBias(dusk.mSun.mIrradiance, dusk.mAmbient) * adapted);
            EXPECT_NE(dusk.mExposureBias, exposureBias(dusk.mSun.mIrradiance, recorded) * adapted);
        }

        /// A room's `AMBI` record, as Berandas, Propylon Chamber writes it: ambient `15, 15, 15`,
        /// sunlight `10, 16, 16`, fog `15, 21, 21` at a depth of one. Red is the low byte.
        ESM::Cell::AMBIstruct makeRoom(std::uint32_t ambient, std::uint32_t sunlight, std::uint32_t fog)
        {
            return ESM::Cell::AMBIstruct{
                .mAmbient = ambient, .mSunlight = sunlight, .mFog = fog, .mFogDensity = 1.0f
            };
        }

        /// A room is lit by its own record and by nothing else, and it has no sun in it.
        ///
        /// **The sunlight is light and not a sun.** `configureAmbient` aims a directional light down
        /// an arbitrary vector, which traced is a hard shadow off a direction the content never
        /// chose and a bright seam through every join in the shell — so the record's sunlight keeps
        /// its energy and loses its direction, over `INV_FOUR_PI`.
        ///
        /// A directional source of irradiance `E` delivers `E / 4` averaged over every orientation a
        /// surface can take, and a uniform hemisphere of radiance `L` delivers `pi L` to all of
        /// them, so `L = E / 4pi` is the same light with the direction taken out. `DAYLIGHT / 4pi`
        /// is `8 * 0.0795775 = 0.636620` of the decoded colour.
        ///
        /// A record's colour is `0x00BBGGRR`, so `0x0010100A` is a red of ten and a green and blue of
        /// sixteen. The ambient decodes `15 / 255 = 0.058824` to `((0.058824 + 0.055) / 1.055)^2.4 =
        /// 0.0047770` in every channel. Red: `10 / 255 = 0.039216` is under the curve's knee, so it
        /// decodes `0.039216 / 12.92 = 0.0030353` and the sum is
        /// `0.0047770 + 0.0030353 * 0.636620 = 0.0067093`. Green and blue: `16 / 255` decodes
        /// `0.0051815` and the sum is `0.0080756`. A landing's ambient is a quarter of the ambient and a
        /// fifth of the spread: red `0.0047770 / 4 + 0.0030353 * 0.636620 / 5 = 0.0015808`, green and blue
        /// `0.0047770 / 4 + 0.0051815 * 0.636620 / 5 = 0.0018540`. The surface's with no bounce is a
        /// twentieth of the sum, `0.00033547` and `0.00040378`, and the water's a half, `0.0033547` and
        /// `0.0040378`.
        TEST(RtxRoomLightTest, aRoomIsLitByItsRecordAndHasNoSunInIt)
        {
            const ESM::Cell::AMBIstruct chamber = makeRoom(0x000F0F0F, 0x0010100A, 0x0015150F);
            const Daylight room = makeRoomLight(chamber);

            // **Nothing anywhere gates a room's sun on a second field**, so a zero irradiance is the
            // whole of it: no direct term, no shadow ray, no disc drawn, and the kernel's `sunUp`
            // answers no. `Sun::mIrradiance` carries that invariant.
            EXPECT_EQ(room.mLight.mSun.mIrradiance, osg::Vec3f(0.0f, 0.0f, 0.0f));
            EXPECT_EQ(room.mLight.mSunAloft.mIrradiance, osg::Vec3f(0.0f, 0.0f, 0.0f)) << "and no deck over it";

            EXPECT_NEAR(room.mLight.mAmbient.x(), 0.0011305f, 1e-6f);
            EXPECT_NEAR(room.mLight.mAmbient.y(), 0.0013217f, 1e-6f);
            EXPECT_NEAR(room.mLight.mAmbient.z(), 0.0013217f, 1e-6f);
            EXPECT_NEAR(room.mLight.mSurfaceAmbient.x(), 0.00023483f, 1e-7f);
            EXPECT_NEAR(room.mLight.mSurfaceAmbient.y(), 0.00028265f, 1e-7f);
            EXPECT_NEAR(room.mLight.mSurfaceAmbient.z(), 0.00028265f, 1e-7f) << "blue shares the green byte";
            EXPECT_NEAR(room.mLight.mWaterAmbient.x(), 0.0033547f, 1e-6f);
            EXPECT_NEAR(room.mLight.mWaterAmbient.y(), 0.0040378f, 1e-6f);
            EXPECT_NEAR(room.mLight.mWaterAmbient.z(), 0.0040378f, 1e-6f);

            EXPECT_EQ(room.mSkyHorizon, decodeColour(0x0015150Fu));
            EXPECT_EQ(room.mSkyZenith, room.mSkyHorizon);

            const Fog air = roomFog(decodeColour(0x0015150Fu), 1.0f);
            EXPECT_EQ(room.mFog.mColour, air.mColour);
            EXPECT_FLOAT_EQ(room.mFog.mExtinction, air.mExtinction);

            EXPECT_FLOAT_EQ(room.mStarFade, 0.0f);
            EXPECT_FLOAT_EQ(room.mLight.mExposureBias, std::exp2(Rtx::Shaders::EXPOSURE_LIT_STOPS))
                << "a room takes the lit scenes' stops, and no hour's";
            EXPECT_EQ(room.mLight.mDaylightGain, 1.0f) << "a room has no day to lift";

            // **The spread is the sunlight's doing and nothing else's**: the same room with its
            // sunlight written black keeps the record's ambient exactly, so what the row above adds
            // came from the `AMBI` and not from a floor put under every interior.
            const Daylight unlit = makeRoomLight(makeRoom(0x000F0F0F, 0x00000000, 0x0015150F));
            EXPECT_EQ(unlit.mLight.mAmbient, decodeColour(0x000F0F0Fu) * 0.18f);
            EXPECT_LT(unlit.mLight.mAmbient.x(), room.mLight.mAmbient.x()) << "and at a landing";
            EXPECT_EQ(unlit.mLight.mSurfaceAmbient, decodeColour(0x000F0F0Fu) * 0.035f);
            EXPECT_LT(unlit.mLight.mSurfaceAmbient.x(), room.mLight.mSurfaceAmbient.x())
                << "and the sunlight is worth something";

            // **A cell that wrote no record is a black room**, in the game and here: its `mAmbi` is
            // the zeros the loader left, and both hosts hand those over rather than checking
            // `mHasAmbi` first.
            ESM::Cell unwritten;
            unwritten.mHasAmbi = false;
            const Daylight bare = makeRoomLight(unwritten.mAmbi);
            EXPECT_EQ(bare.mLight.mSun.mIrradiance, osg::Vec3f(0.0f, 0.0f, 0.0f));
            EXPECT_EQ(bare.mLight.mAmbient, osg::Vec3f(0.0f, 0.0f, 0.0f));
            EXPECT_FLOAT_EQ(bare.mFog.mExtinction, 0.0f);
        }
    }
}
