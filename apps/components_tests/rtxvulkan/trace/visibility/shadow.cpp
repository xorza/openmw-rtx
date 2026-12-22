#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <span>
#include <utility>
#include <vector>

#include <gtest/gtest.h>

#include <osg/Math>
#include <osg/Vec3f>

#include <apps/components_tests/rtx/support/geometry.hpp>
#include <apps/components_tests/rtx/support/shadowalpha.hpp>
#include <apps/components_tests/rtx/support/testcamera.hpp>
#include <apps/components_tests/rtx/support/testtexture.hpp>
#include <components/rtx/frame/reconstruction.hpp>
#include <components/rtx/renderer/channel.hpp>
#include <components/rtx/scene/light.hpp>
#include <components/rtx/scene/material.hpp>
#include <components/rtx/scene/scenedesc.hpp>
#include <components/rtx/scene/sceneidentities.hpp>
#include <components/rtx/shaders/colour.h>
#include <components/rtx/shaders/gbuffer.h>
#include <components/rtx/shaders/scene.h>
#include <components/rtx/shaders/sky.h>
#include <components/rtx/shaders/visibility.h>
#include <components/rtx/world/moon.hpp>
#include <components/rtx/world/wavespectrum.hpp>
#include <components/rtxvulkan/shaders/shared/fields.h>
#include <components/vfs/pathutil.hpp>

#include "fixture.hpp"

namespace Rtx::Testing
{
    namespace
    {
        /// The floor the sun lights: level at nought, or a hundred units under water whose surface is
        /// at nought, which `camera` is told — so the sun's bit is what the water's refraction found.
        SceneDesc floorOf(SceneIdentities& identities, bool flooded, Shaders::VisibilityConstants& camera)
        {
            if (flooded)
            {
                camera.mWaterLevel = 0.0f;
                return makeFlooded(identities, 4000.0f, 100.0f);
            }

            SceneDesc scene(identities);
            addQuad(scene, sheetAt(4000.0f, 0.0f));
            return scene;
        }

        /// A floor every ray reaches, and a floor no ray reaches, come back exact. Every tile of either is
        /// cleared (each receiver and its neighbours alike), so nothing is filtered and the composite
        /// multiplies the sun by exactly one or nought: the shadow denoiser's frame is the trace's with the
        /// rays' own bits, value for value. The bits are read off `CHANNEL_SHADOWED`: all one under the open
        /// sky, all nought under the roof, with the sun's light behind both. So too for a flooded floor's field
        /// that refracts, whose bit is what the refraction found; the field that reflects finds the black sky
        /// and holds no sun. A flooded floor's pixels split, and a split pixel of a frame the cascade composes is
        /// blended from the halves the composing level kept (`splitblend.comp`), so it stands within two steps of
        /// a half of the trace's.
        TEST_F(RtxVisibilityTest, theShadowDenoiserLeavesAFloorWhollyLitOrWhollyShadowedExact)
        {
            SceneIdentities identities;
            constexpr std::uint32_t size = 64;

            for (const bool flooded : { false, true })
                for (const bool roofed : { false, true })
                {
                    SCOPED_TRACE(flooded ? "flooded" : "dry");
                    SCOPED_TRACE(roofed ? "roofed" : "open");
                    Shaders::VisibilityConstants camera = overheadSun(size);
                    SceneDesc scene = floorOf(identities, flooded, camera);
                    if (roofed)
                        addQuad(scene, roofOver(-4000.0f, 4000.0f, 2000.0f));

                    const Frame raw
                        = shoot(scene, {}, camera, size, { .mSea = SeaState{ .mSignificantHeight = 0.0f } });

                    std::vector<float> sunlit;
                    mProbe.readChannel(Channel::Shadowed, sunlit);
                    ASSERT_EQ(sunlit.size(), std::size_t{ size } * size * 4);
                    const std::uint32_t swap = Shaders::fieldSwapOf(camera.mFrame);
                    for (std::size_t value = 0; value < sunlit.size(); value += 4)
                    {
                        const std::size_t pixel = value / 4;
                        const Shaders::uvec2 at(
                            static_cast<std::uint32_t>(pixel % size), static_cast<std::uint32_t>(pixel / size));
                        if (flooded && Shaders::fieldOf(at, swap) == 0u)
                        {
                            ASSERT_EQ(sunlit[value], 0.0f) << "the reflection's pixel " << pixel << " holds sun";
                            continue;
                        }
                        ASSERT_GT(sunlit[value], 0.0f) << "the sun lights every pixel of the floor, roofed or not";
                        ASSERT_EQ(Testing::shadowBit(sunlit[value + 3]), roofed ? 0.0f : 1.0f) << "pixel " << value / 4;
                    }

                    const Frame filtered = shoot(scene, {}, camera, size,
                        { .mSea = SeaState{ .mSignificantHeight = 0.0f }, .mFilter = true, .mLoss = HistoryLoss::Cut });
                    if (!flooded)
                    {
                        EXPECT_EQ(filtered.mRadiance, raw.mRadiance);
                        continue;
                    }
                    ASSERT_EQ(filtered.mRadiance.size(), raw.mRadiance.size());
                    for (std::size_t value = 0; value < raw.mRadiance.size(); ++value)
                        ASSERT_NEAR(filtered.mRadiance[value], raw.mRadiance[value], raw.mRadiance[value] * 0x1p-9f)
                            << "value " << value;
                }

            // And a picture with shadows off is open to the sky under the water as over it. A slab in the water
            // fifty units over the flooded floor, over half of it, under a sun 45 degrees off the zenith from
            // that side: bent to 32 degrees under the surface, its shadow runs `50 tan 32°` = 31 units past the
            // slab's edge onto the bed the eye sees. The leg under the surface asked the occluders itself,
            // where the leg over it asked the flag.
            {
                SCOPED_TRACE("a slab in the water");
                Shaders::VisibilityConstants camera = overheadSun(size);
                const float zenith = osg::DegreesToRadians(45.0f);
                camera.mSun = Shaders::sunSource(
                    osg::Vec3f(-std::sin(zenith), 0.0f, std::cos(zenith)), osg::Vec3f(2.0f, 2.0f, 2.0f));
                SceneDesc scene = floorOf(identities, true, camera);
                addQuad(scene, roofOver(-4000.0f, 0.0f, -50.0f));
                for (const std::uint32_t noShadows : { 0u, 1u })
                {
                    camera.mNoSkyShadows = noShadows;
                    shoot(scene, {}, camera, size, { .mSea = SeaState{ .mSignificantHeight = 0.0f } });
                    std::vector<float> sunlit;
                    mProbe.readChannel(Channel::Shadowed, sunlit);
                    std::size_t shadowed = 0;
                    for (std::size_t value = 0; value < sunlit.size(); value += 4)
                        shadowed += Testing::shadowOpen(sunlit[value + 3]) ? 0 : 1;
                    if (noShadows == 0u)
                        EXPECT_GT(shadowed, std::size_t{ 2 } * size)
                            << "the slab cast no shadow, or this proves nothing";
                    else
                        EXPECT_EQ(shadowed, 0u) << "a picture with shadows off kept a shadow under the water";
                }
            }

            // And the roofed floor beside a wall the sun does not light stays dark. The wall faces the eye
            // square to the overhead sun, so the sun adds nothing to it and its bit is one, nothing having been
            // split off it; counted in the temporal pass's local mean, those bits would hold the floor at the
            // wall's foot up to a seam of sunlight the roof hides. The roof's penumbra is `2000 * 0.0349` = 70
            // units, fourteen pixels, so the temporal pass blends rather than handing each bit on. The roof
            // reaches past the floor on every side, so no sun lands where a bounce could carry it back and every
            // value of the frame is nought. The eye looks 20 degrees down at the wall's foot, so the frame's top
            // edge meets the wall 150 + 300 tan 10° = 203 units up, under its top, and its bottom edge the floor.
            SCOPED_TRACE("beside a wall");
            Shaders::VisibilityConstants camera = Testing::makeCamera(
                osg::Vec3f(0.0f, -300.0f, 150.0f), osg::Vec3f(0.0f, 0.0f, 40.0f), 60.0f, size, size, 100000.0f);
            camera.mSkyHorizon = osg::Vec3f();
            camera.mSkyZenith = osg::Vec3f();
            camera.mSun = Shaders::sunSource(osg::Vec3f(0.0f, 0.0f, 1.0f), osg::Vec3f(2.0f, 2.0f, 2.0f));
            SceneDesc scene(identities);
            addQuad(scene, sheetAt(4000.0f, 0.0f));
            addQuad(scene,
                std::array<osg::Vec3f, 4>{ osg::Vec3f(-8000.0f, -8000.0f, 2000.0f),
                    osg::Vec3f(8000.0f, -8000.0f, 2000.0f), osg::Vec3f(8000.0f, 8000.0f, 2000.0f),
                    osg::Vec3f(-8000.0f, 8000.0f, 2000.0f) });
            addQuad(scene,
                std::array<osg::Vec3f, 4>{ osg::Vec3f(-4000.0f, 0.0f, 0.0f), osg::Vec3f(4000.0f, 0.0f, 0.0f),
                    osg::Vec3f(4000.0f, 0.0f, 400.0f), osg::Vec3f(-4000.0f, 0.0f, 400.0f) });

            const Frame raw = shoot(scene, {}, camera, size, {});

            std::vector<float> sunlit;
            mProbe.readChannel(Channel::Shadowed, sunlit);
            std::size_t floor = 0;
            std::size_t wall = 0;
            for (std::size_t value = 0; value < sunlit.size(); value += 4)
            {
                const bool lit = sunlit[value] > 0.0f;
                ASSERT_EQ(Testing::shadowBit(sunlit[value + 3]), lit ? 0.0f : 1.0f) << "pixel " << value / 4;
                ++(lit ? floor : wall);
            }
            ASSERT_GT(floor, std::size_t{ 8 } * size) << "no floor under the wall, or this proves nothing";
            ASSERT_GT(wall, std::size_t{ 8 } * size) << "no wall over the floor, or this proves nothing";

            const Frame filtered = shoot(scene, {}, camera, size,
                { .mFrames = 16, .mAverage = false, .mFilter = true, .mLoss = HistoryLoss::Cut });
            EXPECT_EQ(filtered.mRadiance, raw.mRadiance);
        }

        /// The floor at a wall's foot is shadowed by the wall, however near it stands. A sun 14 degrees up
        /// behind a wall and the eye ten units off its foot, where a pixel is a fifth of a unit of floor: a
        /// shadow ray from the floor `d` short of the wall meets it after `d / cos 14°` = `1.031 d`, so every
        /// floor point within a unit of the wall asks about an occluder nearer than a unit, which a ray that
        /// skipped its first unit never met, and lit.
        ///
        /// Drawn from both faces and from the one facing the floor, which is Mournhold's city wall: a
        /// quasi-exterior's shell faces in, and a sun ray that culled the face it met went through it and lit
        /// the plaza at its foot (`skyLightAsk`). Every pixel the sun adds light to is floor in front of the
        /// wall, and its bit is nought.
        TEST_F(RtxVisibilityTest, theFloorAtAWallsFootIsShadowedByTheWallNoMatterHowNear)
        {
            constexpr std::uint32_t size = 64;
            Shaders::VisibilityConstants camera = Testing::makeCamera(
                osg::Vec3f(0.0f, -8.0f, 8.0f), osg::Vec3f(0.0f, -1.0f, 0.0f), 60.0f, size, size, 100000.0f);
            camera.mSkyHorizon = osg::Vec3f();
            camera.mSkyZenith = osg::Vec3f();
            const float elevation = osg::DegreesToRadians(14.0f);
            camera.mSun = Shaders::sunSource(
                osg::Vec3f(0.0f, std::cos(elevation), std::sin(elevation)), osg::Vec3f(2.0f, 2.0f, 2.0f));

            // As built, the wall faces -Y: toward the floor and the eye, away from the sun.
            for (const bool twoSided : { true, false })
            {
                SceneIdentities identities;
                SceneDesc scene(identities);
                addQuad(scene, sheetAt(4000.0f, 0.0f));
                const MaterialIndex wall = scene.addMaterial(
                    Material{ .mDiffuseColour = osg::Vec3f(0.5f, 0.5f, 0.5f), .mTwoSided = twoSided });
                addQuad(scene,
                    std::array<osg::Vec3f, 4>{ osg::Vec3f(-4000.0f, 0.0f, 0.0f), osg::Vec3f(4000.0f, 0.0f, 0.0f),
                        osg::Vec3f(4000.0f, 0.0f, 400.0f), osg::Vec3f(-4000.0f, 0.0f, 400.0f) },
                    wall);

                shoot(scene, {}, camera, size, {});

                std::vector<float> sunlit;
                mProbe.readChannel(Channel::Shadowed, sunlit);
                ASSERT_EQ(sunlit.size(), std::size_t{ size } * size * 4);
                std::size_t floor = 0;
                for (std::size_t value = 0; value < sunlit.size(); value += 4)
                {
                    if (!(sunlit[value] > 0.0f))
                        continue;
                    ++floor;
                    EXPECT_FALSE(Testing::shadowOpen(sunlit[value + 3]))
                        << "pixel " << value / 4 << " lit through the wall, two-sided " << twoSided;
                }
                ASSERT_GT(floor, std::size_t{ 8 } * size)
                    << "no floor before the wall, or this proves nothing, two-sided " << twoSided;
            }
        }

        /// The sky's shadowed light is every source's, and a source under a floor draws no bit. An open floor
        /// under the sun overhead, with Masser up at 60 degrees from the zenith: by day a thousandth of the
        /// sun, at dusk a fifth of the light and blue where the sun is red.
        ///
        /// `CHANNEL_SHADOWED.rgb` is the sum of what each source delivers, `E cos / pi` times the grey's albedo
        /// of a half, in every pixel of one frame: the sun's `(2, 1, 0.5) / 2 pi` and Masser's
        /// `E * cos 60° / 2 pi` beside it (a pick of one source over its chance would put each pixel's hue on
        /// the pick). Nothing stands on the floor, so every bit is one and the penumbra says whether it was
        /// drawn. With no floor, the default, a bit is drawn wherever a second source lights the pixel at all,
        /// the daylight moon too (`SHADOW_PENUMBRA_DRAWN`); under a floor of 1/64 the daylight moon is under
        /// it and the sun holds all but it (`SHADOW_PENUMBRA_CLEAR`), and the dusk moon is over it and drawn.
        TEST_F(RtxVisibilityTest, theSkysShadowedLightIsEverySourcesAndAMinorOneDrawsNoBit)
        {
            SceneIdentities identities;
            constexpr std::uint32_t size = 32;
            const osg::Vec3f sunlight(2.0f, 1.0f, 0.5f);
            const float tilt = osg::DegreesToRadians(60.0f);

            const auto underMoon = [&](const osg::Vec3f& moonlight, float floor) {
                Shaders::VisibilityConstants camera = overheadSun(size);
                camera.mSun = Shaders::sunSource(osg::Vec3f(0.0f, 0.0f, 1.0f), sunlight);
                Shaders::MoonDisc masser{};
                masser.mSource = Shaders::skySource(
                    osg::Vec3f(0.0f, std::sin(tilt), std::cos(tilt)), moonlight, moonAngularRadius(94.0f));
                masser.mRight = osg::Vec3f(1.0f, 0.0f, 0.0f);
                masser.mUp = osg::Vec3f(0.0f, -std::cos(tilt), std::sin(tilt));
                masser.mColour = osg::Vec3f(1.0f, 1.0f, 1.0f);
                masser.mAlpha = 1.0f;
                masser.mFace = Shaders::NO_TEXTURE;
                camera.mMoons[0] = masser;
                camera.mMoons[1] = Shaders::MoonDisc{};

                SceneDesc scene(identities);
                addQuad(scene, sheetAt(4000.0f, 0.0f));
                shoot(scene, {}, camera, size, { .mShadowFloor = floor });

                std::vector<float> shadowed;
                std::vector<float> penumbra;
                mProbe.readChannel(Channel::Shadowed, shadowed);
                Testing::penumbraeOf(shadowed, penumbra);
                EXPECT_EQ(shadowed.size(), std::size_t{ size } * size * 4);

                const osg::Vec3f sum = (sunlight + moonlight * std::cos(tilt)) * (0.5f * Shaders::INV_PI);
                for (std::size_t pixel = 0; pixel < shadowed.size() / 4; ++pixel)
                {
                    for (std::size_t channel = 0; channel < 3; ++channel)
                        EXPECT_NEAR(shadowed[pixel * 4 + channel], sum[static_cast<std::int32_t>(channel)],
                            sum[static_cast<std::int32_t>(channel)] * 1e-5f)
                            << "pixel " << pixel << ", channel " << channel;
                    EXPECT_TRUE(Testing::shadowOpen(shadowed[pixel * 4 + 3])) << "pixel " << pixel;
                }
                return penumbra;
            };

            const osg::Vec3f daylightMoon = sunlight * 0.002f;
            for (const float width : underMoon(daylightMoon, Shaders::SHADOW_DRAW_FLOOR))
                ASSERT_EQ(width, Shaders::SHADOW_PENUMBRA_DRAWN) << "a second source with no floor drew no bit";
            for (const float width : underMoon(daylightMoon, 1.0f / 64.0f))
                ASSERT_EQ(width, Shaders::SHADOW_PENUMBRA_CLEAR) << "a moon under the floor drew the sun's bit";

            // Masser's weight is `(0.5, 0.5, 2) * cos 60°` against the sun's `(2, 1, 0.5)`, in
            // luminance 0.3042 against 1.1765: a fifth of the sky, so over the floor and drawn.
            for (const float width : underMoon(osg::Vec3f(0.5f, 0.5f, 2.0f), 1.0f / 64.0f))
                ASSERT_EQ(width, Shaders::SHADOW_PENUMBRA_DRAWN) << "a dusk moon drew no bit";
        }

        /// A thin hard shadow keeps its depth through the denoiser, and a bit's penumbra is its occluder's
        /// distance times the source's half angle. A bar 40 units wide, 100 over the floor under the overhead
        /// sun, seen from 300 units up at 96 pixels square, with no indirect light so the sun is the frame: its
        /// shadow is 7 to 9 pixels wide.
        ///
        /// By hand: the sun's cone is stated here at a sine of 0.0349 (two degrees, not the look's
        /// `SUN_SHADOW_RADIUS`, so how hard a shadow is stays this test's own), a tangent of 0.03493, so a ray
        /// stopped by the bar 100 units up has a penumbra 3.493 units in radius. A pixel there is
        /// `mSpreadAngle` × its distance wide and the floor under the bar stands 300 to 360 units from the
        /// eye, so the penumbra is under one pixel and a shadow that hard is noiseless; every open ray holds
        /// `SHADOW_PENUMBRA_CLEAR`. So the denoised frame is the raw one, value for value, after 96 frames of
        /// history whose last draws what the raw frame draws: the temporal pass hands a hard bit on as it is
        /// and no filter level is narrower than nothing.
        TEST_F(RtxVisibilityTest, aThinHardShadowKeepsItsDepth)
        {
            SceneIdentities identities;
            constexpr std::uint32_t size = 96;
            constexpr std::uint32_t frames = 96;
            const float limb = twoDegreeLimb();
            Shaders::VisibilityConstants camera = overheadSun(size);
            camera.mSun.mLimb = limb;
            SceneDesc scene(identities);
            addQuad(scene, sheetAt(4000.0f, 0.0f));
            addQuad(scene, roofOver(-100.0f, -60.0f, 100.0f));

            const Frame raw = shoot(scene, {}, camera, size, { .mFrames = 1, .mFirstFrame = 300 + frames - 1 });

            std::vector<float> bits;
            std::vector<float> widths;
            mProbe.readChannel(Channel::Shadowed, bits);
            Testing::penumbraeOf(bits, widths);

            const auto sine = static_cast<double>(limb);
            const double radius = 100.0 * sine / std::sqrt(1.0 - sine * sine);
            const auto spread = static_cast<double>(camera.mEyes.mWorld.mSpreadAngle);
            const auto widest = static_cast<float>(radius / (spread * 300.0));
            const auto narrowest = static_cast<float>(radius / (spread * 360.0));
            ASSERT_LT(widest, 1.0f) << "a penumbra the denoiser does not count as hard proves nothing";

            std::size_t stopped = 0;
            for (std::size_t pixel = 0; pixel < bits.size() / 4; ++pixel)
            {
                const float width = widths[pixel];
                if (Testing::shadowOpen(bits[pixel * 4 + 3]))
                {
                    ASSERT_EQ(width, Shaders::SHADOW_PENUMBRA_CLEAR) << "an open ray at pixel " << pixel;
                    continue;
                }
                ++stopped;
                EXPECT_GE(width, narrowest * 0.999f) << "pixel " << pixel;
                EXPECT_LE(width, widest * 1.001f) << "pixel " << pixel;
            }
            EXPECT_GT(stopped, std::size_t{ 7 } * size) << "the bar cast less than the shadow it casts";

            const Frame denoised = shoot(scene, {}, camera, size,
                { .mFrames = frames,
                    .mAverage = false,
                    .mFirstFrame = 300,
                    .mFilter = true,
                    .mLoss = HistoryLoss::Cut });
            EXPECT_EQ(denoised.mRadiance, raw.mRadiance);
        }

        /// A penumbra is its nearest occluder's, laid on the receiver, and a stopped ray lets everything
        /// through. The bar of `aThinHardShadowKeepsItsDepth` over a floor seen from 300 units up, a pixel
        /// 3.61 to 4.66 units across, under that test's own sun of two degrees (sine 0.0349), so how hard a
        /// penumbra is stays this test's and not the look's `SUN_SHADOW_RADIUS`.
        ///
        /// A sun 60 degrees from the zenith across the bar from -x, the bar 20 units up and a roof 500 up over
        /// the whole floor: every ray is stopped and beside the bar, where its shadow falls `20 tan 60°` =
        /// 34.6 units toward +x, the nearest solid is the bar. Its penumbra is
        /// `20 / cos 60° * 0.03493 / cos 60°` = 2.79 units on the floor, under a pixel; the roof's is
        /// `500 / cos 60° * 0.03493 / cos 60°` = 69.9 units, over fifteen pixels. A ray that ended on the first
        /// solid traversal found would take the roof's on whichever pixels it found the roof first.
        ///
        /// The same sun and the bar 100 up with no roof, its shadow 173 units off it: the bar stands
        /// `100 / cos 60°` = 200 along the ray and the penumbra square to the light, `200 * 0.03493`, lies up
        /// to `1 / cos 60°` = twice as long on the floor along the light's azimuth: 13.97 units, the reach the
        /// shadow denoiser is handed.
        ///
        /// And under a black pane half there at 40 units over the whole floor and a roof over half the floor
        /// at 100, the eye 30 units up under them both: every pixel's shadowed light is the sun's whole,
        /// `2 * 0.5 / pi` = 0.31831, and what the pane lets through is drawn into the bit. The roofed half's
        /// bit is shut whatever the stopped ray met first and its penumbra the roof's; the open half's is open
        /// on half its draws, the pane's opacity, and takes the drawn reach. Over 32 frames of at least 768
        /// such pixels, n >= 24576 independent draws of a half: the mean's deviation is `0.5 / sqrt(n)` <=
        /// 0.0032, held at four of it.
        TEST_F(RtxVisibilityTest, aPenumbraIsItsNearestOccludersOnTheReceiverAndAStoppedRayLetsAllThrough)
        {
            SceneIdentities identities;
            constexpr std::uint32_t size = 96;
            const float limb = twoDegreeLimb();
            const auto sine = static_cast<double>(limb);
            const double tangent = sine / std::sqrt(1.0 - sine * sine);

            const Shaders::VisibilityConstants overhead = overheadSun(size);
            const auto spread = static_cast<double>(overhead.mEyes.mWorld.mSpreadAngle);
            const float zenith = osg::DegreesToRadians(60.0f);
            Shaders::VisibilityConstants tilted = overhead;
            tilted.mSun = Shaders::sunSource(
                osg::Vec3f(-std::sin(zenith), 0.0f, std::cos(zenith)), osg::Vec3f(2.0f, 2.0f, 2.0f));
            tilted.mSun.mLimb = limb;

            const auto widthsUnder = [&](float barHeight, bool roofed) {
                SceneDesc scene(identities);
                addQuad(scene, sheetAt(4000.0f, 0.0f));
                if (roofed)
                    addQuad(scene, roofOver(-4000.0f, 4000.0f, 500.0f));
                addQuad(scene, roofOver(-100.0f, -60.0f, barHeight));
                shoot(scene, {}, tilted, size, {});

                std::vector<float> shadowed;
                mProbe.readChannel(Channel::Shadowed, shadowed);
                std::vector<float> widths;
                Testing::penumbraeOf(shadowed, widths);
                return widths;
            };

            // Within the frame a pixel is `spread * 300` to `spread * 387` units across.
            const auto pixels
                = [&](double units, double distance) { return static_cast<float>(units / (spread * distance)); };
            const double barOnFloor = 20.0 / 0.5 * tangent / 0.5;
            const double roofOnFloor = 500.0 / 0.5 * tangent / 0.5;
            ASSERT_LT(pixels(barOnFloor, 300.0), 1.0f);
            ASSERT_GT(pixels(roofOnFloor, 387.0), 10.0f);
            std::size_t barred = 0;
            for (const float width : widthsUnder(20.0f, true))
            {
                ASSERT_LT(width, Shaders::SHADOW_PENUMBRA_CLEAR) << "the roof stops every ray";
                ASSERT_TRUE(width < 1.0f || width > 10.0f) << "a penumbra of neither occluder: " << width;
                barred += width < 1.0f ? 1 : 0;
            }
            EXPECT_GT(barred, std::size_t{ 5 } * size) << "the bar's shadow took a farther occluder's penumbra";

            // The ray is aimed across the disc, whose half angle is `asin 0.0349` = 2.0 degrees, so it
            // meets the bar `100 / cos 62°` to `100 / cos 58°` along it.
            const double half = std::asin(sine);
            const double nearest = 100.0 / std::cos(double{ zenith } - half);
            const double farthest = 100.0 / std::cos(double{ zenith } + half);
            std::size_t stopped = 0;
            for (const float width : widthsUnder(100.0f, false))
            {
                if (width == Shaders::SHADOW_PENUMBRA_CLEAR)
                    continue;
                ++stopped;
                EXPECT_GE(width, pixels(nearest * tangent / 0.5, 387.0) * 0.999f) << "the penumbra square to the light";
                EXPECT_LE(width, pixels(farthest * tangent / 0.5, 300.0) * 1.001f);
            }
            EXPECT_GT(stopped, std::size_t{ 7 } * size) << "the bar cast less than the shadow it casts";

            Shaders::VisibilityConstants between = Testing::makeCamera(
                osg::Vec3f(0.0f, -1.0f, 30.0f), osg::Vec3f(0.0f, 0.0f, 0.0f), 60.0f, size, size, 100000.0f);
            between.mSkyHorizon = osg::Vec3f();
            between.mSkyZenith = osg::Vec3f();
            between.mSun = overhead.mSun;
            SceneDesc scene(identities);
            addQuad(scene, sheetAt(4000.0f, 0.0f));
            addPane(scene, sheetAt(4000.0f, 40.0f), osg::Vec4f(0.0f, 0.0f, 0.0f, 0.5f), 1.0f, true);
            addQuad(scene, roofOver(-4000.0f, 0.0f, 100.0f));
            constexpr std::uint32_t frames = 32;
            const float sunlit = Shaders::INV_PI;
            std::vector<float> shadowed;
            std::vector<float> penumbrae;
            std::size_t drawn = 0;
            std::size_t opened = 0;
            std::size_t roofed = 0;
            shoot(scene, {}, between, size, { .mFrames = frames, .mAverage = false, .mEachFrame = [&](const Frame&) {
                                                 mProbe.readChannel(Channel::Shadowed, shadowed);
                                                 Testing::penumbraeOf(shadowed, penumbrae);
                                                 for (std::size_t pixel = 0; pixel < penumbrae.size(); ++pixel)
                                                 {
                                                     EXPECT_NEAR(shadowed[pixel * 4], sunlit, 2e-3f)
                                                         << "pixel " << pixel;
                                                     const float bit = Testing::shadowBit(shadowed[pixel * 4 + 3]);
                                                     if (penumbrae[pixel] == Shaders::SHADOW_PENUMBRA_DRAWN)
                                                     {
                                                         ++drawn;
                                                         opened += bit == 1.0f ? 1 : 0;
                                                         continue;
                                                     }
                                                     EXPECT_EQ(bit, 0.0f) << "pixel " << pixel << " under the roof";
                                                     ++roofed;
                                                 }
                                             } });
            EXPECT_GE(drawn, static_cast<std::size_t>(frames) * 8 * size);
            EXPECT_GE(roofed, static_cast<std::size_t>(frames) * 8 * size);
            const double open = static_cast<double>(opened) / static_cast<double>(drawn);
            EXPECT_NEAR(open, 0.5, 4.0 * 0.5 / std::sqrt(static_cast<double>(drawn)))
                << "the bit's mean is what the pane lets through";
        }

        /// **A pane's dark map leaves its shadow at the pane's own coverage**: a see-through hit's coverage is the
        /// diffuse's alpha alone (`candidateStops`). The black pane of the test above, half there, wears a dark
        /// map whose alpha is 128 of 255, which the eye's hit multiplies in and a shadow ray does not, so the bit
        /// opens on 0.5 of its draws as it does with no dark map, where the dark map's alpha would make it
        /// `1 - 0.5 * 128 / 255` = 0.74902. Over 32 frames of the 96 by 96 floor, n >= 32 * 96 * 96 / 2 draws:
        /// the mean's deviation is `sqrt(0.25 / n)` <= 0.0013, held at four of it, a twentieth of the gap.
        TEST_F(RtxVisibilityTest, aPanesDarkMapLeavesItsShadowAtThePanesOwnCoverage)
        {
            SceneIdentities identities;
            constexpr std::uint32_t size = 96;
            Testing::TestTexture dark;
            const std::array<std::uint8_t, 16> texels{ 255, 255, 255, 128, 255, 255, 255, 128, 255, 255, 255, 128, 255,
                255, 255, 128 };
            Testing::paintFlat(dark, 2, texels, "dark.dds");

            Shaders::VisibilityConstants between = Testing::makeCamera(
                osg::Vec3f(0.0f, -1.0f, 30.0f), osg::Vec3f(0.0f, 0.0f, 0.0f), 60.0f, size, size, 100000.0f);
            between.mSkyHorizon = osg::Vec3f();
            between.mSkyZenith = osg::Vec3f();
            between.mSun = overheadSun(size).mSun;

            SceneDesc scene(identities);
            addQuad(scene, sheetAt(4000.0f, 0.0f));
            const TextureIndex darkMap = scene.textures().add(VFS::Path::NormalizedView("dark.dds"));
            const MaterialIndex stained = scene.addMaterial(Material{
                .mDark = darkMap,
                .mDiffuseColour = osg::Vec3f(0.0f, 0.0f, 0.0f),
                .mOpacity = 0.5f,
                .mAlphaMode = AlphaMode::Blend,
                .mTwoSided = true,
            });
            const std::array<osg::Vec3f, 4> pane = sheetAt(4000.0f, 40.0f);
            scene.addInstance(
                MeshInstance{ .mMesh = Testing::addMesh(scene,
                                  MeshArrays{ .mPositions = pane, .mTexCoords = sQuadUv, .mIndices = sQuadIndices }),
                    .mMaterial = stained });

            constexpr std::uint32_t frames = 32;
            std::vector<float> shadowed;
            std::vector<float> penumbrae;
            std::size_t drawn = 0;
            std::size_t opened = 0;
            shoot(scene, std::span<const TextureData>(&dark.mData, 1), between, size,
                { .mFrames = frames, .mAverage = false, .mEachFrame = [&](const Frame&) {
                     mProbe.readChannel(Channel::Shadowed, shadowed);
                     Testing::penumbraeOf(shadowed, penumbrae);
                     for (std::size_t pixel = 0; pixel < penumbrae.size(); ++pixel)
                         if (penumbrae[pixel] == Shaders::SHADOW_PENUMBRA_DRAWN)
                         {
                             ++drawn;
                             opened += Testing::shadowBit(shadowed[pixel * 4 + 3]) == 1.0f ? 1 : 0;
                         }
                 } });
            ASSERT_GE(drawn, static_cast<std::size_t>(frames) * size * size / 2);
            const double open = static_cast<double>(opened) / static_cast<double>(drawn);
            const double owed = 0.5;
            EXPECT_NEAR(open, owed, 4.0 * std::sqrt(owed * (1.0 - owed) / static_cast<double>(drawn)))
                << "the bit's mean is what the pane lets through, its dark map's alpha aside";
        }

        /// A penumbra's bits are drawn blue, so a little blur takes most of their noise. The roof of the
        /// penumbra test below over half the floor, 2000 units up, where the penumbra runs 140 units across;
        /// one frame's bits, each blurred over the 5 by 5 pixels around it, against the mean of 256 frames'
        /// bits. Drawn from the tile (`STREAM_SUN_DISC`) a pixel's error is arranged against its neighbours'
        /// and the box averages it away; hashed it is white and the box keeps a fifth of it. Asserted as the
        /// blue frame's error under three quarters of the white one's.
        TEST_F(RtxSettlingTest, aPenumbrasBitsAreDrawnBlueSoABlurTakesTheirNoise)
        {
            SceneIdentities identities;
            constexpr std::uint32_t size = 64;
            Shaders::VisibilityConstants camera = overheadSun(size);
            SceneDesc scene(identities);
            addQuad(scene, sheetAt(4000.0f, 0.0f));
            addQuad(scene, roofOver(-4000.0f, 0.0f, 2000.0f));

            std::vector<double> mean(std::size_t{ size } * size, 0.0);
            std::vector<float> bits;
            shoot(scene, {}, camera, size,
                { .mFrames = 256, .mAverage = false, .mEachFrame = [&](const Frame&) {
                     mProbe.readChannel(Channel::Shadowed, bits);
                     for (std::size_t pixel = 0; pixel < mean.size(); ++pixel)
                         mean[pixel] += static_cast<double>(Testing::shadowBit(bits[pixel * 4 + 3])) / 256.0;
                 } });

            const auto blurredError = [&](NoiseSource noise) {
                camera.mFrame = 1000;
                shoot(scene, {}, camera, size, { .mNoise = noise });
                mProbe.readChannel(Channel::Shadowed, bits);
                double squares = 0.0;
                std::size_t counted = 0;
                for (std::int32_t y = 2; y < static_cast<std::int32_t>(size) - 2; ++y)
                    for (std::int32_t x = 2; x < static_cast<std::int32_t>(size) - 2; ++x)
                    {
                        double box = 0.0;
                        double truth = 0.0;
                        for (std::int32_t dy = -2; dy <= 2; ++dy)
                            for (std::int32_t dx = -2; dx <= 2; ++dx)
                            {
                                // An index from signed steps, whole and in range before it is widened.
                                const std::int32_t index = (y + dy) * static_cast<std::int32_t>(size) + x + dx;
                                const auto at = static_cast<std::size_t>(index);
                                box += static_cast<double>(Testing::shadowBit(bits[at * 4 + 3])) / 25.0;
                                truth += mean[at] / 25.0;
                            }
                        squares += (box - truth) * (box - truth);
                        ++counted;
                    }
                return std::sqrt(squares / static_cast<double>(counted));
            };

            const double white = blurredError(NoiseSource::WhiteHash);
            const double blue = blurredError(NoiseSource::BlueNoiseTile);
            ASSERT_GT(white, 0.01) << "a penumbra one ray a pixel draws is noisy, or this proves nothing";
            EXPECT_LT(blue, 0.75 * white) << "blue " << blue << ", white " << white;
        }

        /// The noise of a penumbra comes off and its light stays where it was. A roof over half the floor, two
        /// thousand units up, under a sun whose shadow cone is `SUN_SHADOW_RADIUS` either way: the penumbra is
        /// `2 * 2000 * 0.0524` = 210 units across, three fifths of the 346 the frame spans, and one ray a
        /// pixel speckles it. Measured against a reference of 128 unfiltered frames, one frame's error and the
        /// denoised frame's after sixty-four frames of history, on a dry floor and on a flooded one seen
        /// through the water (whose sun is what the refraction found). Two tests on one body, each 193 frames.
        class RtxPenumbraDenoiseTest : public RtxSettlingTest
        {
        protected:
            /// @param kept the share of the raw frame's error the denoised one may keep.
            void penumbraOn(bool flooded, float kept)
            {
                SceneIdentities identities;
                constexpr std::uint32_t size = 64;
                Shaders::VisibilityConstants camera = overheadSun(size);
                SceneDesc scene = floorOf(identities, flooded, camera);
                addQuad(scene, roofOver(-4000.0f, 0.0f, 2000.0f));

                const Frame reference = shoot(
                    scene, {}, camera, size, { .mSea = SeaState{ .mSignificantHeight = 0.0f }, .mFrames = 128 });

                camera.mFrame = 1000;
                const Frame raw = shoot(scene, {}, camera, size, { .mSea = SeaState{ .mSignificantHeight = 0.0f } });

                const Frame denoised = shoot(scene, {}, camera, size,
                    { .mSea = SeaState{ .mSignificantHeight = 0.0f },
                        .mFrames = 64,
                        .mAverage = false,
                        .mFirstFrame = 2000,
                        .mFilter = true,
                        .mLoss = HistoryLoss::Cut });

                const float rawError = raw.errorFrom(reference);
                const float denoisedError = denoised.errorFrom(reference);
                ASSERT_GT(rawError, 0.01f) << "a penumbra one ray a pixel draws is noisy, or this proves nothing";
                EXPECT_LT(denoisedError, rawError * kept) << "raw " << rawError << ", denoised " << denoisedError;

                // The denoiser keeps the penumbra's light to a quarter of a per cent (+0.03% dry, +0.10%
                // flooded). Its history is read back into its own blend, so it is kept in full floats
                // (`DenoiseHistory`): kept in halves, whose store rounds toward nought here, it stood at -0.57%
                // and -0.41% after these frames. The SDK's contrast step, which darkened the penumbra by 3.4% on
                // purpose, is not ported, and the frame's edge does not count as shadow; either would fail this.
                EXPECT_NEAR(denoised.mean(), reference.mean(), reference.mean() * 0.0025f)
                    << "the denoiser moved the light it was smoothing";
            }
        };

        /// Measured at a thirty-second: 0.0762 raw against 0.0024 denoised, and against a reference of
        /// 128 frames on a low-end AMD integrated GPU 0.0772 against 0.0030. Held under a tenth.
        TEST_F(RtxPenumbraDenoiseTest, theShadowDenoiserTakesTheNoiseOffAPenumbraAndLeavesItsLightWhereItWas)
        {
            penumbraOn(false, 0.1f);
        }

        /// Held under a quarter of the raw error (0.0242 raw against 0.0045 denoised, 0.0047 on a low-end AMD
        /// integrated GPU). The water splits the floor's pixels between its two paths and the reflection finds
        /// a black sky: the composite's blend of each pixel with the four across it takes part of the raw
        /// frame's noise before any filter runs, and the shadow filter finds half its taps, the other field
        /// holding no sun.
        TEST_F(RtxPenumbraDenoiseTest, theShadowDenoiserTakesTheNoiseOffAPenumbraSeenThroughTheWater)
        {
            penumbraOn(true, 0.25f);
        }

        /// A shadow's history takes nothing from a pixel that receives nothing. A floor of two halves on one
        /// plane, the near one lit by a lamp and the far one a material the lamps do not light, so every pixel
        /// of it is a non-receiver whose history holds nought. Bars ten units wide every thirty, thirty over
        /// the floor, cross the seam under a lamp ten units across sixty up, so every tile along the seam holds
        /// lit receivers, receivers in a soft penumbra, and non-receivers. The eye moves half a pixel a frame
        /// across the seam, so each history fetch falls between two texels, one across the seam for the row
        /// beside it. Held against the same run over a floor the lamp lights whole: the near half's rays and
        /// bits are the same in both, so the row beside the seam filters to the same light, and a tap taken
        /// from a non-receiver pulls its history toward nought (+0.7% against the whole floor, the spatial
        /// filter's own difference across the seam; -7.5% with every tap taken).
        TEST_F(RtxVisibilityTest, aShadowsHistoryTakesNothingFromAPixelThatReceivesNothing)
        {
            SceneIdentities identities;
            constexpr std::uint32_t size = 64;
            constexpr std::uint32_t frames = 32;

            // Half of the 346 units the frame spans over its 64 pixels.
            constexpr float step = 2.7f;

            const auto run = [&](bool farLit, std::vector<float>* unshadowed) {
                SceneDesc scene(identities);
                addQuad(scene,
                    std::array<osg::Vec3f, 4>{ osg::Vec3f(-4000.0f, -4000.0f, 0.0f),
                        osg::Vec3f(4000.0f, -4000.0f, 0.0f), osg::Vec3f(4000.0f, 0.0f, 0.0f),
                        osg::Vec3f(-4000.0f, 0.0f, 0.0f) });
                addQuad(scene,
                    std::array<osg::Vec3f, 4>{ osg::Vec3f(-4000.0f, 0.0f, 0.0f), osg::Vec3f(4000.0f, 0.0f, 0.0f),
                        osg::Vec3f(4000.0f, 4000.0f, 0.0f), osg::Vec3f(-4000.0f, 4000.0f, 0.0f) },
                    scene.addMaterial(Material{ .mDiffuseColour = osg::Vec3f(0.5f, 0.5f, 0.5f), .mLampLit = farLit }));
                for (std::int32_t bar = -6; bar <= 6; ++bar)
                {
                    const float middle = 30.0f * static_cast<float>(bar);
                    addQuad(scene,
                        std::array<osg::Vec3f, 4>{ osg::Vec3f(middle - 5.0f, -400.0f, 30.0f),
                            osg::Vec3f(middle + 5.0f, -400.0f, 30.0f), osg::Vec3f(middle + 5.0f, 400.0f, 30.0f),
                            osg::Vec3f(middle - 5.0f, 400.0f, 30.0f) });
                }
                scene.addLight(Light{ .mPosition = osg::Vec3f(0.0f, 0.0f, 60.0f),
                    .mIntensity = osg::Vec3f(4000.0f, 4000.0f, 4000.0f),
                    .mReach = 2000.0f,
                    .mSourceRadius = 10.0f,
                    .mShadowRadius = 10.0f });

                Frame last;
                for (std::uint32_t at = 0; at < frames; ++at)
                {
                    const float along = step * static_cast<float>(at);
                    Shaders::VisibilityConstants camera = Testing::makeCamera(osg::Vec3f(0.0f, along - 1.0f, 300.0f),
                        osg::Vec3f(0.0f, along, 0.0f), 60.0f, size, size, 100000.0f);
                    camera.mSkyHorizon = osg::Vec3f();
                    camera.mSkyZenith = osg::Vec3f();
                    camera.mSun.mIrradiance = osg::Vec3f();
                    camera.mFrame = 3000 + at;
                    last = shoot(scene, {}, camera, size,
                        { .mFilter = true,
                            .mLoss = at == 0 ? HistoryLoss::Cut : HistoryLoss::None,
                            .mSetScene = at == 0 });
                }
                if (unshadowed != nullptr)
                    mProbe.readChannel(Channel::Lamped, *unshadowed);
                return last;
            };

            std::vector<float> unshadowed;
            const Frame seam = run(false, &unshadowed);
            const Frame whole = run(true, nullptr);

            // The near half's row beside the seam: a receiver whose neighbour across it receives
            // nothing, which the bars' own pixels never are.
            const auto receives = [&](std::size_t pixel) {
                return unshadowed[pixel * 4] + unshadowed[pixel * 4 + 1] + unshadowed[pixel * 4 + 2] > 0.0f;
            };
            double seamSum = 0.0;
            double wholeSum = 0.0;
            std::size_t counted = 0;
            for (std::size_t y = 1; y + 1 < size; ++y)
                for (std::size_t x = 0; x < size; ++x)
                {
                    const std::size_t pixel = y * size + x;
                    if (!receives(pixel) || (receives(pixel - size) && receives(pixel + size)))
                        continue;
                    seamSum += static_cast<double>(seam.mRadiance[pixel * 4 + 1]);
                    wholeSum += static_cast<double>(whole.mRadiance[pixel * 4 + 1]);
                    ++counted;
                }

            ASSERT_GE(counted, size / 2) << "the seam is in the frame";
            EXPECT_NEAR(seamSum / wholeSum, 1.0, 0.025) << "the row beside the seam took history from across it";
        }

        /// The lamps' light is the shadow denoiser's, exact where nothing stands in its way and quieter where
        /// something does. Four lamps of four colours over a floor under a black sky, so the lamps are the
        /// frame's whole light: each pixel's reservoir holds one, weighed against the other three, and its ray
        /// decides the bit. The light the bit multiplies is every lamp's summed, so on the open floor, where
        /// every bit is one, one frame is the reference. A square sixty units across, thirty over the floor,
        /// casts four overlapping shadows of four colours, and there the bits are noisy. Measured against 128
        /// unfiltered frames, a raw frame and a denoised one after sixteen of history.
        ///
        /// **128, from the bound's margin**: the reference's own noise, `1 / sqrt(N)` of a raw frame's, adds in
        /// quadrature to the error each frame is measured with, its draws being independent of theirs, so halving
        /// 256 adds at most `sqrt(1/128 - 1/256)` = 0.063 of a raw frame's error to the filtered one's, in
        /// quadrature. Measured at 128: 0.142, 0.167 and 0.148 of the raw error, channel by channel, a sixth under
        /// the bound of 0.2 at the worst.
        TEST_F(RtxVisibilityTest, theLampsLightIsExactOnAnOpenFloorAndTheirShadowsComeOutQuieter)
        {
            constexpr std::uint32_t size = 64;

            Shaders::VisibilityConstants camera = Testing::makeCamera(
                osg::Vec3f(0.0f, -1.0f, 300.0f), osg::Vec3f(0.0f, 0.0f, 0.0f), 60.0f, size, size, 100000.0f);
            camera.mSkyHorizon = osg::Vec3f();
            camera.mSkyZenith = osg::Vec3f();
            camera.mSun.mIrradiance = osg::Vec3f();

            for (const bool blocked : { false, true })
            {
                SceneIdentities identities;
                SCOPED_TRACE(blocked ? "blocked" : "open");
                SceneDesc scene(identities);
                addQuad(scene, sheetAt(4000.0f, 0.0f));
                if (blocked)
                    addQuad(scene,
                        std::array<osg::Vec3f, 4>{ osg::Vec3f(-30.0f, -30.0f, 30.0f), osg::Vec3f(30.0f, -30.0f, 30.0f),
                            osg::Vec3f(30.0f, 30.0f, 30.0f), osg::Vec3f(-30.0f, 30.0f, 30.0f) });

                const std::array<std::pair<osg::Vec2f, osg::Vec3f>, 4> lamps{ {
                    { osg::Vec2f(-100.0f, -100.0f), osg::Vec3f(4000.0f, 0.0f, 0.0f) },
                    { osg::Vec2f(100.0f, -100.0f), osg::Vec3f(0.0f, 4000.0f, 0.0f) },
                    { osg::Vec2f(-100.0f, 100.0f), osg::Vec3f(0.0f, 0.0f, 4000.0f) },
                    { osg::Vec2f(100.0f, 100.0f), osg::Vec3f(4000.0f, 4000.0f, 0.0f) },
                } };
                for (const auto& [place, intensity] : lamps)
                    scene.addLight(Light{
                        .mPosition = osg::Vec3f(place.x(), place.y(), 60.0f),
                        .mIntensity = intensity,
                        .mReach = 500.0f,
                    });

                // The open floor's one frame is the reference, so a reference of four is as good as
                // one of 128 and shorter.
                camera.mFrame = 0;
                const Frame reference = shoot(scene, {}, camera, size, { .mFrames = blocked ? 128u : 4u });

                camera.mFrame = 1000;
                const Frame raw = shoot(scene, {}, camera, size);
                const Frame filtered = shoot(scene, {}, camera, size,
                    { .mFrames = 16,
                        .mAverage = false,
                        .mFirstFrame = 2000,
                        .mFilter = true,
                        .mLoss = HistoryLoss::Cut });

                for (std::size_t channel = 0; channel < 3; ++channel)
                {
                    SCOPED_TRACE(channel);
                    const float rawError = raw.errorFrom(reference, channel);
                    const float filteredError = filtered.errorFrom(reference, channel);
                    if (!blocked)
                    {
                        // Measured at nought: the open floor's frames are its reference to the bit.
                        EXPECT_LT(rawError, 1e-6f) << "one frame of the open floor is not the reference";
                        EXPECT_LT(filteredError, 1e-6f) << "the denoised open floor is not the reference";
                        continue;
                    }

                    ASSERT_GT(rawError, 0.001f)
                        << "four shadows drawn one ray a pixel are noisy, or this proves nothing";
                    // Measured at 0.142 to 0.167 of the raw error, channel by channel.
                    EXPECT_LT(filteredError, rawError * 0.2f) << "raw " << rawError << ", filtered " << filteredError;

                    // Measured within 0.13 to 1.0 per cent. **The ratio estimator's cost**: the bit a
                    // neighbour averages in is another lamp's, so a filtered pixel's visibility is
                    // the lamps' in the shares its neighbours drew, under its own sum's colour.
                    EXPECT_NEAR(filtered.mean(channel), reference.mean(channel), reference.mean(channel) * 0.015f)
                        << "the denoiser moved the light";
                }

                // A floor with no specular map has no lobe, and the lobe's channel holds nought light at no
                // roughness under an albedo of one: what the one clear of a scene with no map leaves there, where
                // no trace of it stores either (`ChannelWrites::mLobe`).
                std::vector<float> lobe;
                mProbe.readChannel(Channel::Specular, lobe);
                std::vector<float> lobeAlbedo;
                mProbe.readChannel(Channel::SpecularAlbedo, lobeAlbedo);
                ASSERT_EQ(lobe.size(), std::size_t{ size } * size * 4);
                ASSERT_EQ(lobeAlbedo.size(), lobe.size());
                for (std::size_t value = 0; value < lobe.size(); value += 4)
                {
                    ASSERT_EQ(osg::Vec3f(lobe[value], lobe[value + 1], lobe[value + 2]), osg::Vec3f())
                        << "pixel " << value / 4 << " of a floor with no lobe";
                    ASSERT_EQ(lobe[value + 3], Shaders::SPECULAR_NO_LOBE) << "pixel " << value / 4;
                    ASSERT_EQ(osg::Vec3f(lobeAlbedo[value], lobeAlbedo[value + 1], lobeAlbedo[value + 2]),
                        osg::Vec3f(1.0f, 1.0f, 1.0f))
                        << "pixel " << value / 4;
                }
            }
        }

        /// **The lamps' share is one fraction once the visible lamp is listed.** A floor under a roof two hundred
        /// units up, lit by a lamp a hundred units over it and by another three hundred up, over the roof, which
        /// stops its rays everywhere. On the first frame no tile has a list and every lamp is one stratum: a
        /// pixel's share is its held lamp's bit, one where it drew the open lamp and nought where it drew the
        /// stopped one, and the frame holds both. Once the open lamp's rays have listed it, the two are a stratum
        /// each, and every lit pixel's share is the open lamp's light over both lamps', the same pixel by pixel as
        /// the light with the stopped lamp out says (`shadowedLamps`): within the unorm's step and a half's rounding
        /// of the light it is measured against.
        ///
        /// **Every frame's lists name the open lamp alone**, the table's first row, in every tile's first slot and
        /// no lamp in the other seven: the stopped lamp's rays reach nothing, so no tile counts it.
        TEST_F(RtxVisibilityTest, theLampsShareIsOneFractionOnceItsOpenLampIsListed)
        {
            SceneIdentities identities;
            constexpr std::uint32_t size = 64;
            constexpr std::size_t pixels = std::size_t{ size } * size;

            const auto sceneWith = [&identities](bool stopped) {
                SceneDesc scene(identities);
                addQuad(scene,
                    std::array<osg::Vec3f, 4>{ osg::Vec3f(-4000.0f, -4000.0f, 0.0f),
                        osg::Vec3f(4000.0f, -4000.0f, 0.0f), osg::Vec3f(4000.0f, 4000.0f, 0.0f),
                        osg::Vec3f(-4000.0f, 4000.0f, 0.0f) },
                    scene.addMaterial(Material{ .mDiffuseColour = osg::Vec3f(0.5f, 0.5f, 0.5f) }));
                addQuad(scene, roofOver(-4000.0f, 4000.0f, 200.0f));
                scene.addLight(Light{ .mPosition = osg::Vec3f(0.0f, 0.0f, 100.0f),
                    .mIntensity = osg::Vec3f(20000.0f, 20000.0f, 20000.0f),
                    .mReach = 3000.0f });
                if (stopped)
                    scene.addLight(Light{ .mPosition = osg::Vec3f(40.0f, 0.0f, 300.0f),
                        .mIntensity = osg::Vec3f(60000.0f, 60000.0f, 60000.0f),
                        .mReach = 3000.0f });
                return scene;
            };

            Shaders::VisibilityConstants camera = Testing::makeCamera(
                osg::Vec3f(0.0f, -1.0f, 150.0f), osg::Vec3f(0.0f, 0.0f, 0.0f), 60.0f, size, size, 100000.0f);
            camera.mSkyHorizon = osg::Vec3f();
            camera.mSkyZenith = osg::Vec3f();
            camera.mSun.mIrradiance = osg::Vec3f();

            std::vector<float> openAlone;
            shoot(sceneWith(false), {}, camera, size);
            mProbe.readChannel(Channel::Lamped, openAlone);
            ASSERT_EQ(openAlone.size(), pixels * 4);

            constexpr std::uint32_t tiles = (size / Shaders::LAMP_LIST_TILE) * (size / Shaders::LAMP_LIST_TILE);
            constexpr std::uint32_t noSlots = Shaders::LAMP_LIST_SLOT_NONE | (Shaders::LAMP_LIST_SLOT_NONE << 16u);
            std::vector<std::uint32_t> lists;

            std::vector<float> light;
            std::vector<float> share;
            std::uint32_t frame = 0;
            std::size_t open = 0;
            std::size_t closed = 0;
            std::size_t checked = 0;
            shoot(sceneWith(true), {}, camera, size,
                { .mFrames = 3, .mAverage = false, .mEachFrame = [&](const Frame&) {
                     mProbe.readLampLists(lists);
                     ASSERT_GE(lists.size(), std::size_t{ tiles } * Shaders::LAMP_LIST_WORDS);
                     for (std::uint32_t tile = 0; tile < tiles; ++tile)
                     {
                         const std::size_t at = std::size_t{ tile } * Shaders::LAMP_LIST_WORDS;
                         ASSERT_EQ(lists[at], 0u | (Shaders::LAMP_LIST_SLOT_NONE << 16u))
                             << "the open lamp alone first, at tile " << tile << ", frame " << frame;
                         for (std::uint32_t word = 1; word < Shaders::LAMP_LIST_WORDS; ++word)
                             ASSERT_EQ(lists[at + word], noSlots) << "tile " << tile << ", frame " << frame;
                     }

                     mProbe.readChannel(Channel::Lamped, light);
                     mProbe.readChannel(Channel::LampedShare, share);
                     ASSERT_EQ(share.size(), pixels);
                     for (std::size_t pixel = 0; pixel < pixels; ++pixel)
                     {
                         const float whole = osg::Vec3f(light[pixel * 4], light[pixel * 4 + 1], light[pixel * 4 + 2])
                             * Shaders::LUMINANCE_WEIGHTS;
                         if (!(whole > 0.0f))
                             continue;
                         if (frame == 0)
                         {
                             ASSERT_TRUE(share[pixel] == 0.0f || share[pixel] == 1.0f)
                                 << "an unlisted frame's share is its bit, at pixel " << pixel;
                             (share[pixel] == 1.0f ? open : closed) += 1;
                             continue;
                         }
                         const float expected
                             = osg::Vec3f(openAlone[pixel * 4], openAlone[pixel * 4 + 1], openAlone[pixel * 4 + 2])
                             * Shaders::LUMINANCE_WEIGHTS / whole;
                         ASSERT_NEAR(share[pixel], expected, 2e-3f) << "pixel " << pixel << ", frame " << frame;
                         ++checked;
                     }
                     ++frame;
                 } });
            ASSERT_EQ(frame, 3u);
            EXPECT_GT(open, 0u) << "no pixel of the first frame drew the open lamp";
            EXPECT_GT(closed, 0u) << "no pixel of the first frame drew the stopped lamp";
            EXPECT_GT(checked, pixels) << "too few lit pixels on the listed frames";
        }

        /// The sun's bit and a lamp's are kept apart, and neither is filtered into the other's light. A floor
        /// under `overheadSun`, roofed two thousand units up so the sun's ray is stopped at every pixel, and a
        /// lamp sixty units over its near half, whose material the lamps light; the far half's they do not. At
        /// every pixel of every frame each source's channel holds its own light and bit, as with the other
        /// source out: the sun's bit nought and the lamp's one. The far half, where the sun's light stands under
        /// a bit of nought, filters to the frame without the lamp: one bit for both, drawn by the light each
        /// adds, would carry the near half's open lamp bits across the seam into the sun's light (the bright
        /// line a replacer's strong sun lobe showed), where this measures no difference at all.
        TEST_F(RtxVisibilityTest, theSunsBitAndALampsAreKeptApartAndNeitherIsFilteredIntoTheOthersLight)
        {
            SceneIdentities identities;
            constexpr std::uint32_t size = 64;
            constexpr std::uint32_t frames = 16;
            constexpr std::size_t pixels = std::size_t{ size } * size;

            const auto sceneWith = [&identities](bool lamp) {
                SceneDesc scene(identities);
                const osg::Vec3f grey(0.5f, 0.5f, 0.5f);
                addQuad(scene,
                    std::array<osg::Vec3f, 4>{ osg::Vec3f(-4000.0f, -4000.0f, 0.0f),
                        osg::Vec3f(4000.0f, -4000.0f, 0.0f), osg::Vec3f(4000.0f, 0.0f, 0.0f),
                        osg::Vec3f(-4000.0f, 0.0f, 0.0f) },
                    scene.addMaterial(Material{ .mDiffuseColour = grey }));
                addQuad(scene,
                    std::array<osg::Vec3f, 4>{ osg::Vec3f(-4000.0f, 0.0f, 0.0f), osg::Vec3f(4000.0f, 0.0f, 0.0f),
                        osg::Vec3f(4000.0f, 4000.0f, 0.0f), osg::Vec3f(-4000.0f, 4000.0f, 0.0f) },
                    scene.addMaterial(Material{ .mDiffuseColour = grey, .mLampLit = false }));
                addQuad(scene, roofOver(-4000.0f, 4000.0f, 2000.0f));
                if (lamp)
                    scene.addLight(Light{
                        .mPosition = osg::Vec3f(0.0f, -100.0f, 60.0f),
                        .mIntensity = osg::Vec3f(40000.0f, 40000.0f, 40000.0f),
                        .mReach = 500.0f,
                    });
                return scene;
            };
            const SceneDesc lit = sceneWith(true);
            const SceneDesc unlit = sceneWith(false);

            Shaders::VisibilityConstants camera = overheadSun(size);
            Shaders::VisibilityConstants sunless = camera;
            sunless.mSun.mIrradiance = osg::Vec3f();

            std::vector<float> sunAlone;
            std::vector<float> lampAlone;
            shoot(unlit, {}, camera, size);
            mProbe.readChannel(Channel::Shadowed, sunAlone);
            shoot(lit, {}, sunless, size);
            mProbe.readChannel(Channel::Lamped, lampAlone);
            ASSERT_EQ(sunAlone.size(), pixels * 4);
            ASSERT_EQ(lampAlone.size(), pixels * 4);

            std::vector<float> sky;
            std::vector<float> lamps;
            std::size_t frame = 0;
            shoot(lit, {}, camera, size, { .mFrames = frames, .mAverage = false, .mEachFrame = [&](const Frame&) {
                                              mProbe.readChannel(Channel::Shadowed, sky);
                                              mProbe.readChannel(Channel::Lamped, lamps);
                                              for (std::size_t value = 0; value < pixels * 4; ++value)
                                              {
                                                  if (value % 4 == 3)
                                                  {
                                                      ASSERT_FALSE(Testing::shadowOpen(sky[value]))
                                                          << "the sun's ray got through at " << value / 4;
                                                      ASSERT_TRUE(Testing::shadowOpen(lamps[value]))
                                                          << "the lamp's ray was stopped at " << value / 4;
                                                      continue;
                                                  }
                                                  ASSERT_NEAR(sky[value], sunAlone[value], 1e-5f * sunAlone[value])
                                                      << "the sun's channel took other light at value " << value
                                                      << ", frame " << frame;
                                                  ASSERT_NEAR(lamps[value], lampAlone[value], 1e-5f * lampAlone[value])
                                                      << "the lamp's channel took other light at value " << value
                                                      << ", frame " << frame;
                                              }
                                              ++frame;
                                          } });
            ASSERT_EQ(frame, frames);

            const Shot filtered{
                .mFrames = frames, .mAverage = false, .mFirstFrame = 1000, .mFilter = true, .mLoss = HistoryLoss::Cut
            };
            const Frame withLamp = shoot(lit, {}, camera, size, filtered);
            mProbe.readChannel(Channel::Shadowed, sky);
            mProbe.readChannel(Channel::Lamped, lamps);
            const Frame withoutLamp = shoot(unlit, {}, camera, size, filtered);

            // The far half: the sun's light under its stopped ray, and nothing of the lamp's.
            float sunLight = 0.0f;
            float worst = 0.0f;
            std::size_t counted = 0;
            for (std::size_t pixel = 0; pixel < pixels; ++pixel)
            {
                const float lampLight = lamps[pixel * 4] + lamps[pixel * 4 + 1] + lamps[pixel * 4 + 2];
                if (sky[pixel * 4 + 1] <= 0.0f || lampLight > 0.0f)
                    continue;
                sunLight = std::max(sunLight, sky[pixel * 4 + 1]);
                for (std::size_t channel = 0; channel < 3; ++channel)
                    worst = std::max(worst,
                        std::abs(withLamp.mRadiance[pixel * 4 + channel] - withoutLamp.mRadiance[pixel * 4 + channel]));
                ++counted;
            }

            ASSERT_GE(counted, pixels / 4) << "the far half is in the frame";
            ASSERT_GT(sunLight, 0.0f) << "a sun that lights nothing proves nothing";
            EXPECT_LE(worst, sunLight * 1e-3f) << "the lamp's bit was filtered into the sun's light";
        }
    }
}
