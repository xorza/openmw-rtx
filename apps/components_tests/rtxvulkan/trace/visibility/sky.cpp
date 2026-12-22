#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <numbers>
#include <optional>
#include <vector>

#include <gtest/gtest.h>

#include <osg/Math>
#include <osg/Matrixf>
#include <osg/Vec2f>
#include <osg/Vec3f>
#include <osg/Vec4f>

#include <apps/components_tests/rtx/support/displaycurve.hpp>
#include <apps/components_tests/rtx/support/geometry.hpp>
#include <apps/components_tests/rtx/support/testcamera.hpp>
#include <apps/components_tests/rtx/support/testtexture.hpp>
#include <components/rtx/frame/camera.hpp>
#include <components/rtx/frame/framepast.hpp>
#include <components/rtx/image/texturedata.hpp>
#include <components/rtx/image/textureformat.hpp>
#include <components/rtx/renderer/channel.hpp>
#include <components/rtx/scene/material.hpp>
#include <components/rtx/scene/mesh.hpp>
#include <components/rtx/scene/scenedesc.hpp>
#include <components/rtx/scene/sceneidentities.hpp>
#include <components/rtx/shaders/gbuffer.h>
#include <components/rtx/shaders/look.h>
#include <components/rtx/shaders/scene.h>
#include <components/rtx/shaders/sky.h>
#include <components/rtx/shaders/visibility.h>
#include <components/rtx/world/moon.hpp>
#include <components/rtx/world/sunglare.hpp>
#include <components/vfs/pathutil.hpp>

#include "fixture.hpp"

namespace Rtx::Testing
{
    namespace
    {
        /// A camera with nothing in the air but the world's edge, under an even sky. The weather's own
        /// extinction stays at nothing so the edge is the only thing between the eye and what it looks at, and
        /// the sky is even so a wall's radiance is exactly its albedo times one number whatever way the bounce
        /// goes.
        Shaders::VisibilityConstants underTheEdge(const osg::Vec3f& eye, std::uint32_t size, float edge)
        {
            Shaders::VisibilityConstants camera
                = Testing::makeCamera(eye, osg::Vec3f(0.0f, 0.0f, 0.0f), 60.0f, size, size, 200000.0f);

            camera.mSkyHorizon = osg::Vec3f(sFoggySky, sFoggySky, sFoggySky);
            camera.mSkyZenith = camera.mSkyHorizon;
            camera.mAmbientFromSky = 1.0f;
            camera.mFogEdge = edge;
            return camera;
        }

        /// A ray that hits nothing comes back with the sky the weather named, not a constant, and
        /// describes no surface: an albedo, a normal and a roughness of nought.
        TEST_F(RtxVisibilityTest, theSkyIsTheWeathersOwnColourAndRunsFromHorizonToZenith)
        {
            SceneIdentities identities;
            constexpr std::uint32_t size = 33;

            // Facing straight up, so the centre pixel looks at the zenith and the frame's edge looks
            // sixty degrees off it. The one wall stands far under the eye, so every ray misses: the
            // wall at the origin holds the eye in its plane, and a ray that starts in a triangle's
            // plane is the driver's to call — AMD's Windows driver met it at a distance of nought.
            Shaders::VisibilityConstants camera = Testing::makeCamera(
                osg::Vec3f(0.0f, 0.0f, 0.0f), osg::Vec3f(0.0f, 1.0f, 0.0f), 60.0f, size, size, 10000.0f);
            camera.mSkyHorizon = osg::Vec3f(1.0f, 0.0f, 0.0f);
            camera.mSkyZenith = osg::Vec3f(0.0f, 0.0f, 1.0f);
            camera.mAmbientFromSky = 1.0f;

            SceneDesc scene(identities);
            addQuad(scene, sWallQuad, std::nullopt, osg::Matrixf::translate(0.0f, 0.0f, -5000.0f));
            const Frame frame = shoot(scene, {}, camera, size);

            // The camera looks level, so the middle row's rays are horizontal: z of zero, which is
            // the horizon end of the mix exactly. Pure red, and no blue at all.
            const std::size_t middle = centreValueOf(size);
            EXPECT_EQ(frame.byte(middle), 255) << "the horizon colour, undiluted";
            EXPECT_EQ(frame.byte(middle + 2), 0);

            // The top row tilts up by tan(30) of the half-frame, so its z is sin of that angle and
            // the mix has moved toward the zenith. Only the direction of the move is asserted: the
            // exact angle is the camera's business and has its own test.
            const std::size_t top = std::size_t{ size / 2 } * 4;
            EXPECT_LT(frame.byte(top), 255) << "less horizon overhead";
            EXPECT_GT(frame.byte(top + 2), 0) << "and some zenith";

            std::vector<float> diffuse;
            std::vector<float> surface;
            mProbe.readChannel(Channel::Albedo, diffuse);
            mProbe.readChannel(Channel::Surface, surface);
            for (std::size_t channel = 0; channel < 3; ++channel)
                EXPECT_EQ(diffuse[middle + channel], 0.0f) << "no albedo, channel " << channel;
            EXPECT_EQ(surface[centreOf(size) * 2], Shaders::SURFACE_NO_NORMAL) << "no normal";
            EXPECT_EQ(surface[centreOf(size) * 2 + 1], 10000.0f) << "as far away as the camera reaches";

            // **A sky `tsky` hid is the fog colour to the top**, as the rasterizer clears to it: the
            // top row shows the horizon's pure red as the middle row does.
            camera.mSkyDrawn = 0;
            const Frame hidden = shoot(scene, {}, camera, size);
            EXPECT_EQ(hidden.byte(top), 255) << "the zenith drawn on a hidden sky";
            EXPECT_EQ(hidden.byte(top + 2), 0);
            EXPECT_EQ(hidden.byte(middle), 255);
        }

        /// Both moons light a floor, and the two slots are one code path. Masser and Secunda are carried in an
        /// array of two and gathered by one pass over it; a shader that reached only the first entry would
        /// leave every Secunda-lit night dark and nothing in a picture would say so while the brighter moon was
        /// up. So the same moon is put in each slot in turn and must light the same floor by the same amount.
        /// A floor of albedo 0.5 under an irradiance of 2 straight down returns `0.5 * 2 / pi` = 0.31831;
        /// nothing stands on the floor, so the shadow ray always clears and the estimate has no variance.
        TEST_F(RtxVisibilityTest, bothMoonsLightAndTheTwoSlotsAreOneCodePath)
        {
            SceneIdentities identities;
            constexpr std::uint32_t size = 32;

            SceneDesc scene(identities);
            addQuad(scene, sheetAt(4000.0f, 0.0f));

            Shaders::VisibilityConstants camera = Testing::makeCamera(
                osg::Vec3f(0.0f, -1.0f, 300.0f), osg::Vec3f(0.0f, 0.0f, 0.0f), 60.0f, size, size, 100000.0f);

            // Nothing else lights the floor, so what arrives is the moon's alone.
            camera.mSkyHorizon = osg::Vec3f();
            camera.mSkyZenith = osg::Vec3f();
            camera.mSun.mIrradiance = osg::Vec3f();

            Shaders::MoonDisc overhead{};
            overhead.mSource = Shaders::skySource(
                osg::Vec3f(0.0f, 0.0f, 1.0f), osg::Vec3f(2.0f, 2.0f, 2.0f), moonAngularRadius(94.0f));
            overhead.mRight = osg::Vec3f(1.0f, 0.0f, 0.0f);
            overhead.mUp = osg::Vec3f(0.0f, 1.0f, 0.0f);
            overhead.mColour = osg::Vec3f(1.0f, 1.0f, 1.0f);
            overhead.mAlpha = 1.0f;
            overhead.mFace = Shaders::NO_TEXTURE;

            const auto litFromSlot = [&](std::size_t slot) {
                camera.mMoons[0] = Shaders::MoonDisc{};
                camera.mMoons[1] = Shaders::MoonDisc{};
                camera.mMoons[slot] = overhead;

                const Frame frame = shoot(scene, {}, camera, size);
                EXPECT_EQ(frame.mHits, size * size);

                return frame.at(centreValueOf(size));
            };

            EXPECT_NEAR(litFromSlot(0), 0.31831f, 0.005f);
            EXPECT_NEAR(litFromSlot(1), 0.31831f, 0.005f) << "the second moon lights nothing";

            // And a moon that delivers nothing lights nothing, which is what a daylit frame reaches
            // for both of them and what keeps it from tracing two shadow rays for no light.
            camera.mMoons[0] = Shaders::MoonDisc{};
            camera.mMoons[1] = Shaders::MoonDisc{};

            const Frame dark = shoot(scene, {}, camera, size);
            EXPECT_EQ(dark.mHits, size * size);
            EXPECT_FLOAT_EQ(dark.at(centreValueOf(size)), 0.0f);
        }

        /// A moon hides the sky behind it, which is the order the engine draws its own in:
        /// `SkyManager::create` builds the sky as atmosphere, night sky, sun, Masser, Secunda, cloud, and
        /// `paintMoon` writes `color.a = maskAlpha` under a `(ONE, ONE_MINUS_SRC_ALPHA)` blend, so an opaque
        /// moon replaces whatever the sun and the other moon put behind it.
        ///
        /// The star field is not in this: the display pass draws it at the resolution the frame is shown at, so
        /// nothing of it reaches the channel measured (`ToneConstants::mStars`).
        ///
        /// A full moon of white at the middle of its disc is `MOON_RADIANCE`: the incidence and emission
        /// cosines are both one, so McEwen's term is `2 * 1 / (1 + 1)`, and the sky behind it is nothing so no
        /// gradient is in the way. A face painted a quarter grey takes it to a quarter, and a face that stands
        /// in is no face: the disc is its colour, as one with none is.
        TEST_F(RtxVisibilityTest, aMoonHidesWhatStandsBehindIt)
        {
            SceneIdentities identities;
            constexpr std::uint32_t size = 32;
            constexpr std::size_t centre = centreValueOf(size);

            constexpr std::array<std::uint8_t, 4> quarter{ 64, 64, 64, 255 };
            std::array<TextureData, 1> face{ describeTexel(quarter) };

            SceneDesc scene(identities);
            scene.textures().add(VFS::Path::NormalizedView("face.dds"));
            addQuad(scene, sheetAt(4000.0f, -2000.0f));

            // Forty-five degrees up along `+y`, which keeps the camera off its own pole.
            Shaders::VisibilityConstants camera = Testing::makeCamera(
                osg::Vec3f(0.0f, 0.0f, 0.0f), osg::Vec3f(0.0f, 1000.0f, 1000.0f), 60.0f, size, size, 100000.0f);

            camera.mSkyHorizon = osg::Vec3f();
            camera.mSkyZenith = osg::Vec3f();
            camera.mSun.mIrradiance = osg::Vec3f();

            const float root = std::sqrt(0.5f);
            Shaders::MoonDisc facing{};
            facing.mSource = Shaders::skySource(osg::Vec3f(0.0f, root, root), osg::Vec3f(), 0.2f);
            facing.mRight = osg::Vec3f(1.0f, 0.0f, 0.0f);
            facing.mUp = osg::Vec3f(0.0f, -root, root);
            facing.mColour = osg::Vec3f(1.0f, 1.0f, 1.0f);
            facing.mLitFrom = osg::Vec3f(0.0f, 0.0f, 1.0f);
            facing.mLunar = 1.0f;
            facing.mAlpha = 1.0f;
            facing.mThroughAir = osg::Vec3f(1.0f, 1.0f, 1.0f);
            facing.mPaint = osg::Vec3f(1.0f, 1.0f, 1.0f);
            facing.mFace = Shaders::NO_TEXTURE;

            const auto sky = [&](std::size_t at) {
                const Frame frame = shoot(scene, face, camera, size);

                return frame.at(at);
            };

            camera.mMoons[0] = facing;
            EXPECT_NEAR(sky(centre), Shaders::MOON_RADIANCE, 0.01f) << "the disc is not what it should be";

            camera.mMoons[0].mFace = 0u;
            EXPECT_NEAR(sky(centre), 64.0f / 255.0f * Shaders::MOON_RADIANCE, 0.01f) << "the face was not read";
            face[0].mSource = TextureSource::StandIn;
            EXPECT_NEAR(sky(centre), Shaders::MOON_RADIANCE, 0.01f) << "a face that stands in was drawn";
            camera.mMoons[0].mFace = Shaders::NO_TEXTURE;

            // The sun put exactly behind it, which is what an eclipse is: the pixel is the sun's and
            // the moon's together, and not the moon's alone.
            camera.mSun = Shaders::sunSource(facing.mSource.mDirection, osg::Vec3f(8.0f, 8.0f, 8.0f));
            camera.mSunDiscColour = osg::Vec3f(1.0f, 1.0f, 1.0f);
            EXPECT_NEAR(sky(centre), Shaders::MOON_RADIANCE, 0.01f) << "the sun came through the moon";

            // And the second moon takes its share of the first, which no maximum over the two could
            // say: put in front, it replaces Masser rather than being added to it.
            camera.mMoons[1] = facing;
            camera.mMoons[1].mColour = osg::Vec3f(0.25f, 0.25f, 0.25f);
            EXPECT_NEAR(sky(centre), 0.25f * Shaders::MOON_RADIANCE, 0.01f) << "two moons were added together";
        }

        /// A painted patch of the night sky adds its sheet where it stands, and nothing where its sheet stands
        /// in. One patch square to the camera's axis, forty-five degrees up, over a sky of nothing and under a
        /// star field faded full, which is what the patches are drawn under. A sheet of one white texel adds
        /// the patch's own radiance at its middle; the stand-in's grey would add a quarter of it, and a patch
        /// whose sheet stands in adds nothing. Nor does one whose mesh's coordinates stop short of the middle,
        /// at 0.4 of the tile, or whose corner is nearer it than the ray.
        TEST_F(RtxVisibilityTest, aSkyPatchAddsItsSheetAndNothingWhereTheSheetStandsIn)
        {
            SceneIdentities identities;
            constexpr std::uint32_t size = 32;
            constexpr std::size_t centre = centreValueOf(size);

            constexpr std::array<std::uint8_t, 4> white{ 255, 255, 255, 255 };
            std::array<TextureData, 1> sheet{ describeTexel(white) };

            SceneDesc scene(identities);
            scene.textures().add(VFS::Path::NormalizedView("nebula.dds"));
            addQuad(scene, sheetAt(4000.0f, -2000.0f));

            Shaders::VisibilityConstants camera = Testing::makeCamera(
                osg::Vec3f(0.0f, 0.0f, 0.0f), osg::Vec3f(0.0f, 1000.0f, 1000.0f), 60.0f, size, size, 100000.0f);
            camera.mSkyHorizon = osg::Vec3f();
            camera.mSkyZenith = osg::Vec3f();
            camera.mSun.mIrradiance = osg::Vec3f();
            camera.mStars.mFade = 1.0f;

            const float root = std::sqrt(0.5f);
            camera.mSkyPatches[0] = Shaders::SkyPatch{
                .mDirection = osg::Vec3f(0.0f, root, root),
                .mCosine = std::cos(0.2f),
                .mAcross = osg::Vec3f(1.0f, 0.0f, 0.5f),
                .mDown = osg::Vec3f(0.0f, -1.0f, 0.5f + osg::PI_4f),
                .mLow = osg::Vec2f(),
                .mHigh = osg::Vec2f(1.0f, 1.0f),
                .mAzimuth = osg::PI_2f,
                .mOverhead = 0u,
                .mRadiance = 0.25f,
                .mTexture = 0u,
            };

            const auto sky = [&]() {
                const Frame frame = shoot(scene, sheet, camera, size);
                return frame.at(centre);
            };

            EXPECT_NEAR(sky(), 0.25f, 1.0e-3f) << "the patch's sheet was not added";
            camera.mSkyPatches[0].mHigh = osg::Vec2f(0.4f, 1.0f);
            EXPECT_EQ(sky(), 0.0f) << "drawn past where the mesh's coordinates run";
            camera.mSkyPatches[0].mHigh = osg::Vec2f(1.0f, 1.0f);
            camera.mSkyPatches[0].mDirection = osg::Vec3f(0.0f, std::cos(1.0f), std::sin(1.0f));
            EXPECT_EQ(sky(), 0.0f) << "drawn past the mesh's furthest corner";
            camera.mSkyPatches[0].mDirection = osg::Vec3f(0.0f, root, root);
            sheet[0].mSource = TextureSource::StandIn;
            EXPECT_EQ(sky(), 0.0f) << "a patch whose sheet stands in was added";
        }

        /// The deck stands in no ray's way: the content dims the sun for each weather (`Sun_*_Color`), and
        /// that is all a deck does to the light under it. A floor of albedo 0.5 under a sun of 2 delivers
        /// `0.5 * 2 / pi` = 0.31831 where nothing stands over it, and a sheet opaque in every texel over the
        /// whole sky, at full opacity, leaves it all of that.
        TEST_F(RtxVisibilityTest, theDeckCastsNoShadow)
        {
            SceneIdentities identities;
            constexpr std::uint32_t size = 32;
            constexpr std::size_t centre = centreValueOf(size);

            SceneDesc scene(identities);
            scene.textures().add(VFS::Path::NormalizedView("cloud.dds"));
            addQuad(scene, sheetAt(4000.0f, 0.0f));

            constexpr std::array<std::uint8_t, 4> solid{ 255, 255, 255, 255 };
            const std::array<TextureData, 1> sheet{ describeTexel(solid) };

            Shaders::VisibilityConstants camera = Testing::makeCamera(
                osg::Vec3f(0.0f, -1.0f, 300.0f), osg::Vec3f(0.0f, 0.0f, 0.0f), 60.0f, size, size, 100000.0f);

            // Nothing else lights the floor, so what arrives is the sun's alone.
            camera.mSkyHorizon = osg::Vec3f();
            camera.mSkyZenith = osg::Vec3f();
            camera.mSun = Shaders::sunSource(osg::Vec3f(0.0f, 0.0f, 1.0f), osg::Vec3f(2.0f, 2.0f, 2.0f));

            camera.mClouds = Shaders::CloudDeck{
                .mOpacity = 1.0f,
                .mAltitude = 30000.0f,
                .mPerTile = osg::Vec2f(0.001f, 0.001f),
                // The one sheet at both ends, as the host names a settled sky: the shader mixes
                // the two unconditionally.
                .mTexture = 0u,
                .mNext = 0u,
            };

            const Frame frame = shoot(scene, sheet, camera, size);
            EXPECT_NEAR(frame.at(centre), 0.31831f, 1.0e-4f) << "the deck shadowed the floor";
        }

        /// The deck takes its shape from what the sheet paints, read against what that sheet averages.
        ///
        /// A sheet of one white texel with the mean moved under it, which is `CloudSheet::mMean`'s ratio
        /// measured four times with no filter in the way. The ratio reaches a cloud in full sun at
        /// `CLOUD_THICKNESS_MAX` times the mean, so a white texel against a mean of one is half way between the
        /// two colours the deck was handed, against a half it is fully lit, and against a quarter it is over
        /// and held there. A sheet nothing could average takes no ratio and reads as the average cloud.
        ///
        /// A sheet that stands in is no sheet: the weather ahead blended in whole, at a quarter of the mean, is
        /// `0.2 + 0.4 * 0.25 / 2 = 0.25`; the same sheet standing in leaves the near one alone at 0.4, and a
        /// near sheet that stands in is no deck, which leaves the sky behind it: nothing. The sky behind is
        /// nothing and the deck covers everything, so the middle pixel carries the deck alone.
        TEST_F(RtxVisibilityTest, theDeckTakesItsShapeFromWhatTheSheetPaints)
        {
            SceneIdentities identities;
            constexpr std::uint32_t size = 32;
            constexpr std::size_t centre = centreValueOf(size);

            SceneDesc scene(identities);
            scene.textures().add(VFS::Path::NormalizedView("cloud.dds"));
            scene.textures().add(VFS::Path::NormalizedView("cloud_ahead.dds"));
            addQuad(scene, sheetAt(4000.0f, -2000.0f));

            constexpr std::array<std::uint8_t, 4> white{ 255, 255, 255, 255 };
            constexpr std::array<std::uint8_t, 4> dim{ 64, 64, 64, 255 };
            std::array<TextureData, 2> sheets{ describeTexel(white, TextureIndex(0)),
                describeTexel(dim, TextureIndex(1)) };

            // Forty-five degrees up, which puts every ray on the deck and none of them on its pole.
            Shaders::VisibilityConstants camera = Testing::makeCamera(
                osg::Vec3f(0.0f, 0.0f, 0.0f), osg::Vec3f(0.0f, 1000.0f, 1000.0f), 60.0f, size, size, 100000.0f);

            camera.mSkyHorizon = osg::Vec3f();
            camera.mSkyZenith = osg::Vec3f();
            camera.mSun.mIrradiance = osg::Vec3f();

            // A flat layer whose fade is far outside the piece of it this sees, so the deck is whole
            // across the frame and the only thing moving is the sheet against its mean.
            camera.mClouds = Shaders::CloudDeck{
                .mOpacity = 1.0f,
                .mLit = osg::Vec3f(0.6f, 0.6f, 0.6f),
                .mShadowed = osg::Vec3f(0.2f, 0.2f, 0.2f),
                .mMean = 1.0f,
                .mAltitude = 1000.0f,
                .mPerTile = osg::Vec2f(0.01f, 0.01f),
                .mRings = osg::Vec3f(100.0f, 200.0f, 300.0f),
                .mTexture = 0u,
                .mNext = 0u,
            };

            const auto deck = [&](float mean) {
                camera.mClouds.mMean = mean;

                const Frame frame = shoot(scene, sheets, camera, size);

                return frame.at(centre);
            };

            EXPECT_NEAR(deck(1.0f), 0.4f, 1.0e-3f) << "a texel at its sheet's own mean is half lit";
            EXPECT_NEAR(deck(0.5f), 0.6f, 1.0e-3f) << "twice the mean is a cloud in full sun";
            EXPECT_NEAR(deck(0.25f), 0.6f, 1.0e-3f) << "and four times over is held there";
            EXPECT_NEAR(deck(0.0f), 0.4f, 1.0e-3f) << "a sheet nobody could average took a ratio anyway";

            // The night's paint is added by the texel itself, white here: `0.4 + 0.1`.
            camera.mClouds.mGlow = osg::Vec3f(0.1f, 0.1f, 0.1f);
            EXPECT_NEAR(deck(1.0f), 0.5f, 1.0e-3f) << "the night's paint was not added";
            camera.mClouds.mGlow = osg::Vec3f();

            camera.mClouds.mNext = 1u;
            camera.mClouds.mBlend = 1.0f;
            EXPECT_NEAR(deck(1.0f), 0.25f, 1.0e-3f) << "the weather ahead, blended in whole";
            sheets[1].mSource = TextureSource::StandIn;
            EXPECT_NEAR(deck(1.0f), 0.4f, 1.0e-3f) << "a sheet ahead that stands in was blended in";
            sheets[1].mSource = TextureSource::File;
            sheets[0].mSource = TextureSource::StandIn;
            EXPECT_EQ(deck(1.0f), 0.0f) << "a deck whose sheet stands in was drawn";
        }

        /// The deck turns about the eye, as the rasterizer turns its cloud mesh about the camera, so the sheet
        /// overhead stays where it is whichever way a storm drives it. A sheet of red, green, blue and white
        /// quadrants at a hundredth of a tile a unit; the eye at `(10025, 25)` has overhead at `(100.25, 0.25)`
        /// on the sheet, the middle of the red texel, where turned a quarter about the world's origin it would
        /// be `(-0.25, 100.25)`, the middle of the green one.
        TEST_F(RtxVisibilityTest, theDeckTurnsAboutTheEyeAndOverheadStaysPut)
        {
            SceneIdentities identities;
            constexpr std::uint32_t size = 33;
            constexpr std::size_t centre = centreValueOf(size);

            SceneDesc scene(identities);
            scene.textures().add(VFS::Path::NormalizedView("cloud.dds"));
            addQuad(scene, sheetAt(100.0f, -2000.0f));

            // Two texels a quadrant, so the filter about a quadrant's middle reads its own colour
            // alone: the centre ray is a unit off overhead, and a turn moves that unit.
            constexpr std::array<std::array<std::uint8_t, 4>, 4> colours{ { { 255, 0, 0, 255 }, { 0, 255, 0, 255 },
                { 0, 0, 255, 255 }, { 255, 255, 255, 255 } } };
            std::array<std::uint8_t, 64> quadrants{};
            for (std::size_t y = 0; y < 4; ++y)
                for (std::size_t x = 0; x < 4; ++x)
                    std::copy_n(colours[(y / 2) * 2 + x / 2].begin(), 4, quadrants.data() + (y * 4 + x) * 4);
            const MipLevel level{ 0, 4, 4 };
            const std::array<TextureData, 1> sheets{ TextureData{
                .mFormat = TextureFormat::Rgba8Unorm,
                .mWidth = 4,
                .mHeight = 4,
                .mBytes = std::as_bytes(std::span(quadrants)),
                .mLevels = std::span(&level, 1),
            } };

            const auto overhead = [&](const osg::Vec3f& eye, const osg::Vec2f& bearing) {
                Shaders::VisibilityConstants camera
                    = Testing::makeCamera(eye, eye + osg::Vec3f(0.0f, 1.0f, 1000.0f), 10.0f, size, size, 100000.0f);
                camera.mSkyHorizon = osg::Vec3f();
                camera.mSkyZenith = osg::Vec3f();
                camera.mSun.mIrradiance = osg::Vec3f();
                camera.mClouds = Shaders::CloudDeck{
                    .mOpacity = 1.0f,
                    .mLit = osg::Vec3f(1.0f, 1.0f, 1.0f),
                    .mShadowed = osg::Vec3f(),
                    .mMean = 1.0f,
                    .mAltitude = 1000.0f,
                    .mPerTile = osg::Vec2f(0.01f, 0.01f),
                    .mBearing = bearing,
                    .mNextBearing = bearing,
                    .mRings = osg::Vec3f(1.0e5f, 2.0e5f, 3.0e5f),
                    .mTexture = 0u,
                    .mNext = 0u,
                };

                const Frame frame = shoot(scene, sheets, camera, size);
                return osg::Vec3f(frame.at(centre), frame.at(centre + 1), frame.at(centre + 2));
            };

            const osg::Vec3f eye(10025.0f, 25.0f, 0.0f);
            const osg::Vec3f north = overhead(eye, osg::Vec2f(1.0f, 0.0f));
            EXPECT_EQ(overhead(eye, osg::Vec2f(0.0f, 1.0f)), north) << "a quarter turn moved the sheet overhead";
            EXPECT_NE(overhead(osg::Vec3f(10075.0f, 25.0f, 0.0f), osg::Vec2f(1.0f, 0.0f)), north)
                << "the sheet's texel is not what this reads";
        }

        /// The deck is read at the level the ray's cone covers where it crosses, as a surface is, and not at
        /// the finest. A sheet whose finest level is white and whose two levels under it are black, looked at
        /// from below at a hundredth of a tile a unit: the cone is the camera's spread over the altitude, about
        /// 0.0053 radians at ten degrees over 33 pixels, so at an altitude of a thousand it covers
        /// `0.0053 × 1000 × 0.01 × 4` = 0.21 of a texel, the finest level, and at a hundred thousand 21 texels,
        /// past the last. White against the sheet's own mean is half lit
        /// (`theDeckTakesItsShapeFromWhatTheSheetPaints`), and black is the shadowed colour of nothing.
        TEST_F(RtxVisibilityTest, theDeckIsReadAtTheLevelItsConeCovers)
        {
            SceneIdentities identities;
            constexpr std::uint32_t size = 33;
            constexpr std::size_t centre = centreValueOf(size);

            SceneDesc scene(identities);
            scene.textures().add(VFS::Path::NormalizedView("cloud.dds"));
            addQuad(scene, sheetAt(100.0f, -2000.0f));

            std::array<std::uint8_t, (16 + 4 + 1) * 4> chain{};
            for (std::size_t texel = 0; texel < 21; ++texel)
            {
                const std::uint8_t paint = texel < 16 ? 255 : 0;
                chain[texel * 4] = paint;
                chain[texel * 4 + 1] = paint;
                chain[texel * 4 + 2] = paint;
                chain[texel * 4 + 3] = 255;
            }
            const std::array<MipLevel, 3> levels{ MipLevel{ 0, 4, 4 }, MipLevel{ 64, 2, 2 }, MipLevel{ 80, 1, 1 } };
            const std::array<TextureData, 1> sheets{ TextureData{
                .mFormat = TextureFormat::Rgba8Unorm,
                .mWidth = 4,
                .mHeight = 4,
                .mBytes = std::as_bytes(std::span(chain)),
                .mLevels = levels,
            } };

            const auto overhead = [&](float altitude) {
                Shaders::VisibilityConstants camera
                    = Testing::makeCamera(osg::Vec3f(), osg::Vec3f(0.0f, 1.0f, 1000.0f), 10.0f, size, size, 100000.0f);
                camera.mSkyHorizon = osg::Vec3f();
                camera.mSkyZenith = osg::Vec3f();
                camera.mSun.mIrradiance = osg::Vec3f();
                camera.mClouds = Shaders::CloudDeck{
                    .mOpacity = 1.0f,
                    .mLit = osg::Vec3f(1.0f, 1.0f, 1.0f),
                    .mShadowed = osg::Vec3f(),
                    .mMean = 1.0f,
                    .mAltitude = altitude,
                    .mPerTile = osg::Vec2f(0.01f, 0.01f),
                    .mBearing = osg::Vec2f(1.0f, 0.0f),
                    .mNextBearing = osg::Vec2f(1.0f, 0.0f),
                    .mRings = osg::Vec3f(1.0e5f, 2.0e5f, 3.0e5f),
                    .mTexture = 0u,
                    .mNext = 0u,
                };

                return shoot(scene, sheets, camera, size).at(centre);
            };

            const float near = overhead(1000.0f);
            const float far = overhead(100000.0f);
            EXPECT_NEAR(near, 0.5f, 1.0e-3f) << "a cone a fifth of a texel wide read past the finest level";
            EXPECT_NEAR(far, 0.0f, 1.0e-3f) << "a cone twenty texels wide read the finest level";
            EXPECT_NE(near, far);
        }

        /// The display pass draws the star field, and draws it only where a ray reached the sky: a point
        /// source is what an upscaler removes, so the trace does not draw it and the only place to check it is
        /// the picture, after the tone curve (`renderPicture`). That costs exactness: the assertions are about
        /// which pixels carry a star and not how bright one is. A sheet of one white texel, so every direction
        /// the field reaches carries one. Half the view is a floor four hundred units down and half is sky, and
        /// the floor must be as dark with the field as without it: a star drawn over geometry is the failure.
        TEST_F(RtxVisibilityTest, theDisplayPassDrawsTheFieldOnlyOverSky)
        {
            SceneIdentities identities;
            constexpr std::uint32_t size = 32;

            SceneDesc scene(identities);
            scene.textures().add(VFS::Path::NormalizedView("white.dds"));
            addQuad(scene, sheetAt(4000.0f, -400.0f));

            constexpr std::array<std::uint8_t, 4> white{ 255, 255, 255, 255 };
            std::array<TextureData, 1> sheet{ describeTexel(white) };

            Shaders::VisibilityConstants camera = Testing::makeCamera(
                osg::Vec3f(0.0f, -2000.0f, 0.0f), osg::Vec3f(0.0f, 0.0f, 0.0f), 60.0f, size, size, 100000.0f);

            camera.mSkyHorizon = osg::Vec3f();
            camera.mSkyZenith = osg::Vec3f();
            camera.mSun.mIrradiance = osg::Vec3f();

            const auto brightest = [&](bool stars) {
                camera.mStars = stars ? Shaders::StarField{ .mFade = 1.0f,
                    .mTurn = 0.0f,
                    .mTile = 1.0f,
                    .mHorizon = 0.0f,
                    .mTexture = 0u }
                                      : noStars();

                // **At an exposure of one, held**: the frame is black but for the field, which the
                // meter never sees, and a black frame leaves a measured eye where it stood.
                std::vector<std::uint8_t> pixels;
                shoot(scene, sheet, camera, size);
                mRenderer.readPixels(pixels);

                std::array<std::uint8_t, 2> halves{ 0, 0 };
                for (std::uint32_t row = 0; row < size; ++row)
                    for (std::uint32_t column = 0; column < size; ++column)
                    {
                        const std::size_t at = (std::size_t{ row } * size + column) * 4;
                        const std::size_t half = row < size / 2 ? 0u : 1u;

                        halves[half] = std::max(halves[half], pixels[at]);
                    }

                return halves;
            };

            const std::array<std::uint8_t, 2> without = brightest(false);
            const std::array<std::uint8_t, 2> with = brightest(true);

            EXPECT_EQ(without[0], 0) << "the sky was not empty to begin with";
            EXPECT_GT(with[0], 128) << "the field was not drawn at all";
            EXPECT_EQ(with[1], without[1]) << "a star was drawn over the floor";

            // **And a moon puts the field out, which is the one thing this pass cannot see.** The
            // sky is composited in `skyRadiance` and the field is drawn after the upscaler, so what
            // the moons and the deck left of it has to travel with the pixel — `Channel::Backdrop`
            // is that number. A disc of black, so what is measured is the covering and not the face.
            const float root = std::sqrt(0.5f);
            Shaders::MoonDisc covering{};
            covering.mSource = Shaders::skySource(osg::Vec3f(0.0f, root, root), osg::Vec3f(), 1.2f);
            covering.mRight = osg::Vec3f(1.0f, 0.0f, 0.0f);
            covering.mUp = osg::Vec3f(0.0f, -root, root);
            covering.mColour = osg::Vec3f();
            covering.mThroughAir = osg::Vec3f(1.0f, 1.0f, 1.0f);
            covering.mPaint = osg::Vec3f(1.0f, 1.0f, 1.0f);
            covering.mAlpha = 1.0f;
            covering.mFace = Shaders::NO_TEXTURE;

            camera.mMoons[0] = covering;
            EXPECT_EQ(brightest(true)[0], without[0]) << "a star was drawn through a moon";

            // The same disc, not there: it covers nothing and the field comes back. Which is what
            // says the covering was the cause, rather than the black the disc is painted.
            camera.mMoons[0].mAlpha = 0.0f;
            EXPECT_GT(brightest(true)[0], 128) << "the moon was not what put the field out";

            // And a field whose sheet stands in draws nothing, where its grey would be a star in
            // every direction.
            sheet[0].mSource = TextureSource::StandIn;
            EXPECT_EQ(brightest(true)[0], without[0]) << "a field whose sheet stands in drew stars";
        }

        /// The sun glare fader washes the whole picture by how much of the sun's quad the eye can see, faded by
        /// how far the eye's axis stands from the sun.
        ///
        /// `SunGlareCallback`, measured at a corner the sun is nowhere near. The wash is a full-screen quad
        /// added in the display's own values, so a corner of black sky under pure red at a strength of 0.4
        /// reads exactly `0.4 * 255 = 102` red; the same eye turned twenty degrees off a sun that fades out at
        /// ninety reads `0.4 * (1 - 20 / 90) * 255 = 79.3`, so 79; a wall across the view hides the whole quad
        /// and the wash is nothing; a strength of nought is a frame with no fader. A fresh history on every
        /// shot, so the share is what this frame's rays found and not an easing from the shot before.
        ///
        /// The player's arms over the left half of the disc leave half of it seen, whatever their own field of
        /// view. The disc is the sun's quad on the screen and an even frame splits it between two columns into
        /// mirror halves: `0.4 * 0.5 * 255 = 51`. Counted along the arms' own ninety-degree eye under the
        /// world's sixty, an arm pixel lies `tan(45) / tan(30)` = 1.73 times as far off the axis, so the disc's
        /// six pixels on the arms' side would count as two and the share read `6 / 8`.
        TEST_F(RtxVisibilityTest, theSunGlareFaderWashesByWhatTheEyeSeesOfTheSun)
        {
            SceneIdentities identities;
            constexpr std::uint32_t size = 32;

            // The top right, which the arms below leave open.
            constexpr std::size_t corner = (static_cast<std::size_t>(size - 1)) * 4;

            constexpr std::array<std::uint8_t, 4> white{ 255, 255, 255, 255 };
            const std::array<TextureData, 1> sheet{ describeTexel(white) };

            struct Read
            {
                std::uint8_t mRed;
                std::uint8_t mGreen;
            };

            /// @param armsDegrees where not nought, the arms' field of view, and the arms a card over
            ///        the left half of the picture five hundred units out.
            const auto washed = [&](float strength, float offAxisDegrees, bool walled, float armsDegrees = 0.0f) {
                SceneDesc scene(identities);
                scene.textures().add(VFS::Path::NormalizedView("white.dds"));
                addQuad(scene, sheetAt(4000.0f, -400.0f));
                if (walled)
                    addQuad(scene, wallAt(500.0f));
                if (armsDegrees > 0.0f)
                    scene.addInstance(MeshInstance{
                        .mMesh = addQuadMesh(scene, uprightQuadAt(4000.0f, -1500.0f, osg::Vec2f(-4000.0f, 0.0f))),
                        .mClass = InstanceClass::FirstPerson });

                Shaders::VisibilityConstants camera = Testing::makeCamera(
                    osg::Vec3f(0.0f, -2000.0f, 0.0f), osg::Vec3f(0.0f, 0.0f, 0.0f), 60.0f, size, size, 100000.0f);
                camera.mSkyHorizon = osg::Vec3f();
                camera.mSkyZenith = osg::Vec3f();
                camera.mAmbient = osg::Vec3f();

                const float off = osg::DegreesToRadians(offAxisDegrees);
                camera.mSun
                    = Shaders::sunSource(osg::Vec3f(std::sin(off), std::cos(off), 0.0f), osg::Vec3f(4.0f, 4.0f, 4.0f));
                if (armsDegrees > 0.0f)
                    camera.mEyes.mArms = cameraAtFieldOfView(camera.mEyes.mWorld, armsDegrees).value();

                const SunGlare fader{
                    .mFader = Sky::SunGlareFader{ .mColour = osg::Vec3f(1.0f, 0.0f, 0.0f),
                        .mMax = 1.0f,
                        .mAngleMax = osg::DegreesToRadians(90.0f) },
                    .mFade = strength,
                };
                shoot(scene, sheet, camera, size, Shot{ .mLoss = HistoryLoss::Cut, .mGlare = fader });

                std::vector<std::uint8_t> pixels;
                mRenderer.readPixels(pixels);
                requireFrame(pixels, size);

                return Read{ pixels[corner], pixels[corner + 1] };
            };

            const Read open = washed(0.4f, 0.0f, false);
            EXPECT_EQ(open.mRed, 102);
            EXPECT_EQ(open.mGreen, 0);

            const Read turned = washed(0.4f, 20.0f, false);
            EXPECT_EQ(turned.mRed, 79);
            EXPECT_EQ(turned.mGreen, 0);

            const Read hidden = washed(0.4f, 0.0f, true);
            EXPECT_EQ(hidden.mRed, hidden.mGreen) << "a wall across the sun's quad left a wash";

            const Read none = washed(0.0f, 0.0f, false);
            EXPECT_EQ(none.mRed, 0);
            EXPECT_EQ(none.mGreen, 0);

            const Read armsAsWide = washed(0.4f, 0.0f, false, 60.0f);
            EXPECT_EQ(armsAsWide.mRed, 51) << "arms over half the disc";
            EXPECT_EQ(armsAsWide.mGreen, 0);

            const Read armsWider = washed(0.4f, 0.0f, false, 90.0f);
            EXPECT_EQ(armsWider.mRed, 51) << "the disc counted along the arms' own eye";
            EXPECT_EQ(armsWider.mGreen, 0);
        }

        /// **Night-Eye's lift is light the composite adds before anything upscales**, by what each lit thing the
        /// pixel shows reflects of an ambient, at the eye's white, and the meter takes it back. The rasterizer adds
        /// `0.7 × magnitude / 100` to the ambient of every fragment it lights, in the sum it adds the emissive in,
        /// so a fragment shows `texture × A × lift` more; the trace shows it as it shows a glow, `SHOWN_WHITE` at
        /// an exposure of one here (`liftLightOf`).
        ///
        /// - A floor in the dark shows the lift alone: diffuse colour a half and ambient a quarter,
        ///   untextured, so its ambient albedo is 0.25 and a lift of 0.2 adds `0.25 × 0.2 × SHOWN_WHITE`; the
        ///   diffuse colour is not in it, and the frame is that light and nothing else.
        /// - Half a white pane over it shows half of each: `(0.5 × 1 + 0.5 × 0.25) × 0.2 × SHOWN_WHITE`.
        /// - Lit by a sky under an exposure the frame measures for itself, the lift adds its channel to the light,
        ///   and the meter, which takes it back, ends where it would without it: a lift twice as strong shows
        ///   twice the light the frame after.
        /// - Flat water splits a pixel between its two rays, each field holding its one path's by twice its
        ///   share. The eye grazing it at ten degrees reflects `0.02 + 0.98 (1 - sin 10°)^5` = 0.39745 of a grey
        ///   wall, whose ambient albedo is its half. The refraction finds nothing under it, and the sky the
        ///   mirror shows without the wall is lit by no ambient.
        TEST_F(RtxVisibilityTest, nightEyesLiftIsLightTheCompositeAddsByTheAmbientAlbedoAndTheMeterTakesBack)
        {
            SceneIdentities identities;
            constexpr std::uint32_t size = 16;
            constexpr std::size_t centre = centreValueOf(size);
            const osg::Vec3f lift(0.2f, 0.2f, 0.2f);

            Shaders::VisibilityConstants dark = Testing::makeCamera(
                osg::Vec3f(0.0f, -1.0f, 300.0f), osg::Vec3f(0.0f, 0.0f, 0.0f), 60.0f, size, size, 100000.0f);
            dark.mSkyHorizon = osg::Vec3f();
            dark.mSkyZenith = osg::Vec3f();
            dark.mSun.mIrradiance = osg::Vec3f();
            dark.mAmbient = osg::Vec3f();

            const auto floor = [&identities](bool paned) {
                SceneDesc scene(identities);
                addQuad(scene, sheetAt(4000.0f, 0.0f),
                    scene.addMaterial(Material{ .mDiffuseColour = osg::Vec3f(0.5f, 0.5f, 0.5f),
                        .mAmbientColour = osg::Vec3f(0.25f, 0.25f, 0.25f) }));
                if (paned)
                    addPane(scene, sheetAt(40.0f, 150.0f), osg::Vec4f(1.0f, 1.0f, 1.0f, 0.5f));
                return scene;
            };

            // The channel's red at the centre, and the composed frame's there.
            struct Read
            {
                float mChannel;
                float mComposed;
            };
            const auto read
                = [&](const SceneDesc& scene, const Shaders::VisibilityConstants& camera, const Shot& shot) {
                      const Frame frame = shoot(scene, {}, camera, size, shot);
                      std::vector<float> lifted;
                      mProbe.readChannel(Channel::Lift, lifted);
                      return Read{ lifted[centre], frame.at(centre) };
                  };
            // Within a half's rounding, which the channel and the frame are stored at.
            const auto half = [](float value) { return value * 0x1p-10f; };

            const float bareLight = 0.25f * 0.2f * shownWhite();
            const Read bare = read(floor(false), dark, Shot{ .mNightEye = lift });
            EXPECT_NEAR(bare.mChannel, bareLight, half(bareLight));
            EXPECT_EQ(bare.mComposed, bare.mChannel) << "the lift by the ambient albedo, and nothing else, in the dark";
            const Read none = read(floor(false), dark, Shot{});
            EXPECT_EQ(none.mChannel, 0.0f);
            EXPECT_EQ(none.mComposed, 0.0f) << "and the dark without it";

            const float panedLight = (0.5f * 1.0f + 0.5f * 0.25f) * 0.2f * shownWhite();
            const Read paned = read(floor(true), dark, Shot{ .mNightEye = lift });
            EXPECT_NEAR(paned.mChannel, panedLight, half(panedLight));

            // Lit by a sky, and metered over two frames, the second traced at the eye the first measured.
            Shaders::VisibilityConstants lit = dark;
            lit.mSkyHorizon = osg::Vec3f(0.3f, 0.3f, 0.3f);
            lit.mSkyZenith = lit.mSkyHorizon;
            lit.mAmbientFromSky = 1.0f;
            const Shot metered{ .mFrames = 2, .mAverage = false, .mLoss = HistoryLoss::Cut, .mExposure = std::nullopt };
            Shot meteredLifted = metered;
            meteredLifted.mNightEye = lift;
            Shot meteredLiftedTwice = metered;
            meteredLiftedTwice.mNightEye = lift * 2.0f;

            const Read unlifted = read(floor(false), lit, metered);
            const Read lifted = read(floor(false), lit, meteredLifted);
            const Read liftedTwice = read(floor(false), lit, meteredLiftedTwice);
            ASSERT_GT(unlifted.mComposed, 0.0f) << "the sky lit the floor";
            ASSERT_GT(lifted.mChannel, 0.0f);
            EXPECT_NEAR(lifted.mComposed - unlifted.mComposed, lifted.mChannel, half(lifted.mComposed))
                << "the lift added to the light the sky left";
            EXPECT_NEAR(liftedTwice.mChannel, 2.0f * lifted.mChannel, 0.01f * lifted.mChannel)
                << "the meter took some of the lift back";

            // The water's two paths, by their shares.
            const float fresnel = Shaders::WATER_F0
                + (1.0f - Shaders::WATER_F0) * std::pow(1.0f - std::sin(osg::DegreesToRadians(10.0f)), 5.0f);
            SceneDesc mirrored = makeOpenWater(identities, 4000.0f);
            addQuad(mirrored, sGrazedWall);
            const Shaders::VisibilityConstants grazing = grazingTheWater(size);
            const Shot flat{ .mSea = SeaState{ .mSignificantHeight = 0.0f }, .mNightEye = lift };

            shoot(mirrored, {}, grazing, size, flat);
            std::vector<float> water;
            mProbe.readChannel(Channel::Lift, water);
            const float wallLight = fresnel * 0.5f * 0.2f * shownWhite();
            const float reflected = std::max(water[centre], water[centre + 4]);
            EXPECT_NEAR(reflected, 2.0f * wallLight, 0.02f * wallLight) << "the wall it reflects, by twice its share";
            EXPECT_EQ(std::min(water[centre], water[centre + 4]), 0.0f) << "the refraction, which finds nothing";

            shoot(makeOpenWater(identities, 4000.0f), {}, grazing, size, flat);
            mProbe.readChannel(Channel::Lift, water);
            EXPECT_EQ(water[centre], 0.0f) << "and the sky lit by no ambient";
            EXPECT_EQ(water[centre + 4], 0.0f);
        }

        /// The world's edge is nothing over the ground the player stands on and total at the last cell. It is
        /// the reason for a second element of the air: Morrowind's own fog depth is measured over the same
        /// reach the ground is built to, and clear weather leaves a third of the last cell showing, so the ring
        /// where the terrain stops is visible as a cut.
        ///
        /// An exponential in the range from the eye separates the two. The wall is lit by the sky alone, so it
        /// reads `0.5 * 0.6 = 0.3` with nothing over it and `0.6 - 0.3 * T` with the edge in front (the sky's
        /// own colour in place of what the edge took), `T` being `(1/256)^crossed` for
        ///
        ///     crossed = (exp(range / 0.125) - 1) / (exp(8) - 1),  range = distance / reach,
        ///
        /// with `distance` the ray's own and not its shadow on the ground (the camera runs level, so they
        /// agree). A half, three quarters and all of the reach come to 0.017986, 0.135045 and 1 of the ramp:
        /// transmittances of 0.90507, 0.47290 and 0.003906, radiances of 0.32848, 0.45813 and 0.59883. Those
        /// three are the shape and not just the endpoint: half the world costs six bytes, the next quarter
        /// twenty-five, and the last quarter the rest, where a uniform medium reaching the same place would
        /// have taken half of the near wall with it.
        TEST_F(RtxVisibilityTest, theWorldsEdgeClosesOverTheLastCellAndLeavesTheGroundNearby)
        {
            SceneIdentities identities;
            constexpr std::uint32_t size = 33;
            constexpr std::size_t centre = centreValueOf(size);
            constexpr float reach = 32768.0f;

            const auto look = [&](float distance, bool edged) {
                const Shaders::VisibilityConstants camera
                    = underTheEdge(osg::Vec3f(0.0f, -distance, 0.0f), size, edged ? reach : 0.0f);

                const Frame frame = shoot(makeWall(identities, 400.0f), {}, camera, size);
                return std::int32_t{ frame.byte(centre) };
            };

            EXPECT_NEAR(look(0.5f * reach, true), std::int32_t{ encodeSrgb(0.32848f) }, 1) << "half of the world";
            EXPECT_NEAR(look(0.75f * reach, true), std::int32_t{ encodeSrgb(0.45813f) }, 1) << "three quarters of it";
            EXPECT_NEAR(look(reach, true), std::int32_t{ encodeSrgb(0.59883f) }, 1) << "and the last cell of it";

            // **Which is the sky's own colour to the byte**, and that is what hides a cut edge: the
            // wall is not merely dim at the reach, it is the thing behind it.
            EXPECT_EQ(look(reach, true), std::int32_t{ encodeSrgb(sFoggySky) }) << "the last cell, still showing";

            // And with no edge declared the same wall is untouched at every one of those ranges. A
            // room has no ring of cut ground and pays nothing for one.
            for (const float distance : { 0.5f * reach, 0.75f * reach, reach })
                EXPECT_EQ(look(distance, false), std::int32_t{ encodeSrgb(0.3f) }) << "with no edge at " << distance;
        }

        /// A ray that climbs leaves the world's edge behind, and one that descends never does. What is missing
        /// is a ring on the ground and not a dome over it: air that closed over everything at the reach would
        /// put the horizon's colour across the whole upper sky, so `FOG_EDGE_RISE` cuts it off at twenty-five
        /// degrees of climb. And at no descent whatever, the half that is easy to get wrong: an eye high enough
        /// to see the ring looks down at it, so a mask that read the elevation either way would take the air off
        /// exactly where the world stops hiding itself.
        ///
        /// Three frames of the same wall at the same range, differing only in the elevation the eye reaches it
        /// at. Thirty degrees is `direction.z` of exactly a half against the sine of the twenty-five the mask
        /// ends at, so the smoothstep is saturated either way and the answers are the two ends.
        TEST_F(RtxVisibilityTest, aClimbLeavesTheWorldsEdgeBehindAndADescentNeverDoes)
        {
            SceneIdentities identities;
            constexpr std::uint32_t size = 33;
            constexpr std::size_t centre = centreValueOf(size);
            constexpr float reach = 32768.0f;

            // Past the reach along the ray in all three frames, so the ramp is fully crossed and the
            // mask is the only thing left to differ.
            constexpr float slant = reach / 0.8660254f;
            constexpr float climb = reach * std::numbers::inv_sqrt3_v<float>;

            const auto look = [&](const osg::Vec3f& eye) {
                const Shaders::VisibilityConstants camera = underTheEdge(eye, size, reach);

                const Frame frame = shoot(makeWall(identities, 400.0f), {}, camera, size);
                return std::int32_t{ frame.byte(centre) };
            };

            EXPECT_EQ(look(osg::Vec3f(0.0f, -reach, -climb)), std::int32_t{ encodeSrgb(0.3f) })
                << "a wall the eye had to look up at, hidden anyway";
            EXPECT_EQ(look(osg::Vec3f(0.0f, -reach, climb)), std::int32_t{ encodeSrgb(sFoggySky) })
                << "and the same wall from above it, showing through the cut";
            EXPECT_EQ(look(osg::Vec3f(0.0f, -slant, 0.0f)), std::int32_t{ encodeSrgb(sFoggySky) })
                << "and the same wall along the ground, still showing";
        }

        /// The world's edge leaves the sky exactly where it was, because it scatters the sky's own gradient
        /// and not the fog's colour. The two are one colour at the horizon (Morrowind records `mFogColour` and
        /// `mSkyHorizon` from the same byte triple) but not above it, and air that put the horizon across the
        /// lower sky would flatten the gradient the game draws; handed the gradient, a ray that reaches
        /// nothing gets `g * T + g * (1 - T)`, which is `g`. The fog's colour is set here and is not the
        /// sky's, which makes this an assertion and not a tautology: an edge that in-scattered `mFogColour`
        /// would paint the lower half red. Its extinction stays at nothing, so the weather's march adds none.
        TEST_F(RtxVisibilityTest, theWorldsEdgeLeavesTheSkyExactlyWhereItWas)
        {
            SceneIdentities identities;
            constexpr std::uint32_t size = 48;

            const auto sky = [&](float edge, std::vector<float>& values) {
                Shaders::VisibilityConstants camera = Testing::makeCamera(
                    osg::Vec3f(0.0f, -50000.0f, 0.0f), osg::Vec3f(0.0f, -60000.0f, 0.0f), 90.0f, size, size, 200000.0f);

                camera.mSkyHorizon = osg::Vec3f(0.10f, 0.20f, 0.40f);
                camera.mSkyZenith = osg::Vec3f(0.40f, 0.50f, 0.90f);
                camera.mAmbientFromSky = 1.0f;
                camera.mFogColour = osg::Vec3f(1.0f, 0.0f, 0.0f);
                camera.mFogEdge = edge;

                // A wall behind the camera, because a scene has to hold something. Every ray in the
                // frame misses it and comes back with the sky alone.
                values = shoot(makeWall(identities), {}, camera, size).mRadiance;
            };

            std::vector<float> open;
            std::vector<float> edged;
            sky(0.0f, open);
            sky(32768.0f, edged);

            ASSERT_EQ(open.size(), edged.size());
            for (std::size_t at = 0; at < open.size(); ++at)
                ASSERT_NEAR(edged[at], open[at], 1.0e-5f) << "at " << at;

            // And there is a gradient to leave alone: ninety degrees of frame reaches forty-five either side of
            // the horizon, so the bottom row is under it and the top row's middle looks up at `tan e = 47/48`,
            // where the camera's sky (`Testing::sHemisphereRamp`) has faded `tan e / (1 + tan e)` = 0.494737 of
            // the way: 0.148421 of red's range of 0.3. A flat sky would pass the loop above without saying anything.
            const std::size_t bottom = (std::size_t{ size - 1 } * size + size / 2) * 4;
            EXPECT_NEAR(edged[static_cast<std::size_t>(size / 2) * 4] - edged[bottom], 0.148421f, 1.0e-4f)
                << "the sky's own gradient, still in it";
        }
    }
}
