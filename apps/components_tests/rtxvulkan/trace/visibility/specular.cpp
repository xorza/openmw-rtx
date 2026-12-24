#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

#include <gtest/gtest.h>

#include <osg/Vec3f>

#include <apps/components_tests/rtx/support/geometry.hpp>
#include <apps/components_tests/rtx/support/shadowalpha.hpp>
#include <apps/components_tests/rtx/support/testcamera.hpp>
#include <apps/components_tests/rtx/support/testtexture.hpp>
#include <components/rtx/common/index.hpp>
#include <components/rtx/image/texturedata.hpp>
#include <components/rtx/image/textureencoding.hpp>
#include <components/rtx/image/texturewrap.hpp>
#include <components/rtx/renderer/channel.hpp>
#include <components/rtx/scene/material.hpp>
#include <components/rtx/scene/mesh.hpp>
#include <components/rtx/scene/scenedesc.hpp>
#include <components/rtx/scene/sceneidentities.hpp>
#include <components/rtx/shaders/brdf.h>
#include <components/rtx/shaders/visibility.h>
#include <components/vfs/pathutil.hpp>

#include "fixture.hpp"

namespace Rtx::Testing
{
    namespace
    {
        constexpr std::uint32_t sSize = 64;

        /// A grey diffuse texel.
        constexpr std::array<std::uint8_t, 4> sBaseTexel{ 128, 128, 128, 255 };

        /// A glossy floor under four lamps of four colours and a black sky: the lamps' one draw a
        /// pixel, weighed by its luminance, is the whole of the noise. Its specular map's texel is a
        /// metalness of `metal / 255` at a roughness of `roughness / 255`, open to the light by `open / 255`, all
        /// of it unless a test says: a metal returns its lobe and nothing else, so all of the noise is in the lobe,
        /// and a dielectric has both halves.
        struct GlossyFloor
        {
            std::array<std::uint8_t, 4> mMapTexel;
            std::array<TextureData, 2> mTextures;
            SceneIdentities mIdentities;
            SceneDesc mScene{ mIdentities };

            /// @param lamps the lamps over it, as `addFourLamps` takes them.
            explicit GlossyFloor(std::uint8_t roughness, std::uint8_t metal = 255, std::uint8_t open = 255,
                std::uint32_t lamps = sFourLamps)
                : mMapTexel{ metal, roughness, open, 255 }
                , mTextures{ describeTexel(sBaseTexel, TextureIndex(0)), describeTexel(mMapTexel, TextureIndex(1)) }
            {
                const std::array positions = sheetAt(4000.0f, 0.0f);
                const MeshIndex mesh = Testing::addMesh(
                    mScene, MeshArrays{ .mPositions = positions, .mTexCoords = sQuadUv, .mIndices = sQuadIndices });
                const TextureIndex diffuse = mScene.textures().add(VFS::Path::NormalizedView("base.dds"));
                const TextureIndex map = mScene.textures().add(
                    VFS::Path::NormalizedView("base_spec.dds"), TextureWrap::Repeat, TextureEncoding::Data);
                mScene.addInstance(MeshInstance{ .mMesh = mesh,
                    .mMaterial = mScene.addMaterial(Material{ .mDiffuse = diffuse, .mSpecular = map }) });

                addFourLamps(mScene, overTheFloor, lamps);
            }
        };

        /// A camera over the floor from `eye`, at the middle of it, under a black sky with no sun.
        Shaders::VisibilityConstants darkCameraAt(const osg::Vec3f& eye)
        {
            Shaders::VisibilityConstants camera
                = Testing::makeCamera(eye, osg::Vec3f(0.0f, 0.0f, 0.0f), 60.0f, sSize, sSize, 100000.0f);
            Testing::unlit(camera);
            return camera;
        }

        /// Over a still eye the glossy filter is the mean of its frames. The floor at half roughness: sixteen
        /// frames filtered from an empty history against the same sixteen averaged unfiltered. Under sixteen
        /// frames the blend's weight is one over the count, so the history is the running mean exactly, to the
        /// rounding of its halves (`halfRoundedMeanError`); a half is rounded at random with no bias, so the
        /// frame's light stands within four deviations of that error's mean over the 4096 pixels, which are
        /// drawn apart. The metal has no diffuse half, so the wavelet filters nought and the whole of the
        /// difference from the last raw frame is the glossy filter's.
        TEST_F(RtxVisibilityTest, overAStillEyeTheGlossyFilterIsTheMeanOfItsFrames)
        {
            const GlossyFloor floor(128);
            Shaders::VisibilityConstants camera = darkCameraAt(osg::Vec3f(0.0f, -200.0f, 300.0f));

            const Frame averaged
                = shoot(floor.mScene, floor.mTextures, camera, sSize, { .mFrames = 16, .mFirstFrame = 2000 });
            const Frame filtered = shoot(floor.mScene, floor.mTextures, camera, sSize, filteredRun(16, 2000, false));

            camera.mFrame = 2015;
            const Frame raw = shoot(floor.mScene, floor.mTextures, camera, sSize);

            for (std::size_t channel = 0; channel < 3; ++channel)
            {
                const float rawError = raw.errorFrom(averaged, channel);
                const float filteredError = filtered.errorFrom(averaged, channel);
                ASSERT_GT(rawError, averaged.mean(channel) * 0.05f)
                    << "channel " << channel << ": four lamps drawn one a pixel are noisy";
                const float rounding = halfRoundedMeanError(averaged.rootMeanSquare(channel), rawError, 16, 1);
                EXPECT_LT(filteredError, rounding)
                    << "channel " << channel << ": raw " << rawError << ", filtered " << filteredError;
                EXPECT_NEAR(filtered.mean(channel), averaged.mean(channel), 4.0f * rounding / static_cast<float>(sSize))
                    << "channel " << channel << " keeps its light";
            }
        }

        /// The lamps' split light on a glossy floor is the same in every frame. A dielectric at half roughness
        /// under the four lamps, nothing between lamp and floor: `CHANNEL_LAMPED` holds every lamp's light less
        /// the share its own lobe took, and the held lamp's bit, which is one. A lobe's share taken off the
        /// whole sum by the held lamp's Fresnel term, or the sum scaled by the held lamp's own estimate, would
        /// change with the lamp each pixel holds, in a light nothing filters.
        TEST_F(RtxVisibilityTest, theLampsSplitLightOnAGlossyFloorIsTheSameInEveryFrame)
        {
            const GlossyFloor floor(128, 0);
            Shaders::VisibilityConstants camera = darkCameraAt(osg::Vec3f(0.0f, -200.0f, 300.0f));

            const auto lampedAt = [&](std::uint32_t frame) {
                camera.mFrame = frame;
                shoot(floor.mScene, floor.mTextures, camera, sSize);
                std::vector<float> read;
                mProbe.readChannel(Channel::Lamped, read);
                return read;
            };

            const std::vector<float> first = lampedAt(1000);
            const std::vector<float> second = lampedAt(1001);
            ASSERT_EQ(first.size(), std::size_t{ sSize } * sSize * 4);

            float brightest = 0.0f;
            for (std::size_t value = 0; value < first.size(); ++value)
            {
                if (value % 4 == 3)
                {
                    ASSERT_TRUE(Testing::shadowOpen(first[value])) << "every lamp reaches pixel " << value / 4;
                    continue;
                }
                brightest = std::max(brightest, first[value]);
                ASSERT_EQ(first[value], second[value]) << "value " << value << " moved between two frames";
            }
            ASSERT_GT(brightest, 0.0f) << "a floor the lamps leave dark proves nothing";
        }

        /// **A glossy floor's lamps are each shadowed by their own share of the light.** The dielectric floor with a
        /// square over it that blocks each lamp somewhere, and every lamp drawn by its diffuse light and its highlight
        /// together: a lamp whose highlight the eye stands in is drawn far past its share of the diffuse light, and its
        /// ray read as that share left a lamp's shadow a third as deep as it is, or three times.
        ///
        /// Light adds, so the lamps' share of `CHANNEL_LAMPED` comes in the mean to the light of the four lamps alone,
        /// where nothing is drawn between lamps and one frame is the answer. **Of the luminance**, which the share is
        /// of: one share for the lamps' light together leaves a stopped lamp's colour in it. **And every frame after a
        /// cut**, which holds no tile's list: a list holds the lamps a ray reached apart from the ones it did not, and
        /// over a still eye leaves no draw between them to weigh.
        ///
        /// **Of the whole floor's light**, because each of the four highlights stands in the shadow of a lamp across
        /// from it, `(±83, 50)` and `(±83, -117)` inside squares from 40 to 160 aside: where a lamp's odds stand for
        /// its share, every one of them is too bright, and the errors add where the noise of thousands of pixels
        /// cancels. The sum's deviation is the root of the pixels' variances over the frames, and the mean stands
        /// within four.
        TEST_F(RtxVisibilityTest, aGlossyFloorsLampsAreEachShadowedByTheirOwnShareOfTheLight)
        {
            constexpr std::uint32_t frames = 512;
            constexpr std::size_t pixels = std::size_t{ sSize } * sSize;
            Shaders::VisibilityConstants camera = darkCameraAt(osg::Vec3f(0.0f, -200.0f, 300.0f));

            struct Gathered
            {
                std::vector<double> mSum = std::vector<double>(pixels);
                std::vector<double> mSquares = std::vector<double>(pixels);
            };
            const auto gather = [&](const std::uint32_t lamps, const std::uint32_t count) {
                GlossyFloor floor(96, 0, 255, lamps);
                addSquareUnderLamps(floor.mScene);

                Gathered gathered;
                std::vector<float> light;
                std::vector<float> share;
                for (std::uint32_t frame = 0; frame < count; ++frame)
                {
                    camera.mFrame = frame;
                    shoot(floor.mScene, floor.mTextures, camera, sSize,
                        { .mIndirect = false, .mLoss = HistoryLoss::Cut, .mSetScene = frame == 0 });
                    mProbe.readChannel(Channel::Lamped, light);
                    mProbe.readChannel(Channel::LampedShare, share);
                    EXPECT_EQ(share.size(), pixels);
                    for (std::size_t pixel = 0; pixel < pixels; ++pixel)
                    {
                        const osg::Vec3f whole(light[pixel * 4], light[pixel * 4 + 1], light[pixel * 4 + 2]);
                        const double seen = double{ whole * Shaders::LUMINANCE_WEIGHTS }
                            * Shaders::unpackLampedShare(share[pixel], true);
                        gathered.mSum[pixel] += seen;
                        gathered.mSquares[pixel] += seen * seen;
                    }
                }
                return gathered;
            };

            const Gathered drawn = gather(sFourLamps, frames);
            std::vector<double> alone(pixels);
            for (std::uint32_t lamp = 0; lamp < 4; ++lamp)
            {
                const Gathered one = gather(1u << lamp, 1);
                for (std::size_t pixel = 0; pixel < pixels; ++pixel)
                    alone[pixel] += one.mSum[pixel];
            }

            double variance = 0.0;
            double off = 0.0;
            for (std::size_t pixel = 0; pixel < pixels; ++pixel)
            {
                const double mean = drawn.mSum[pixel] / frames;
                variance += (drawn.mSquares[pixel] / frames - mean * mean) / (frames - 1);
                off += mean - alone[pixel];
            }
            ASSERT_GT(variance, 0.0) << "four shadows drawn a lamp a pixel are noisy, or this proves nothing";
            EXPECT_LT(std::abs(off), 4.0 * std::sqrt(variance)) << off / std::sqrt(variance) << " deviations";
        }

        /// A lobe keeps its history over a turn of the view as wide as the lobe, and no wider. Sixteen
        /// filtered frames from one eye, then one from an eye 150 units aside, which turns the direction the
        /// middle of the floor is seen from by `acos(130000 / (360.56 · 390.51)) = 0.395` radians, at a cosine
        /// to the new eye of `300 / 390.51 = 0.768`. The lobe allows `atan(3 r²)` times that cosine:
        ///
        /// - at a roughness of 77/255 = 0.302, `atan(0.273) · 0.768 = 0.205`: the turn is past it, the history
        ///   is dropped and the frame is the raw frame, but for the half its channels are read back in;
        /// - at one, `atan(3) · 0.768 = 0.959`: the history is kept at `1 - 0.395 / 0.959`, before the two
        ///   smoothsteps, and the frame stands apart from the raw one.
        TEST_F(RtxVisibilityTest, aLobeKeepsItsHistoryOverATurnOfTheViewAsWideAsTheLobe)
        {
            const GlossyFloor smooth(77);
            const GlossyFloor rough(255);
            const auto turnedAndRaw = [&](const GlossyFloor& floor) {
                const Shaders::VisibilityConstants before = darkCameraAt(osg::Vec3f(0.0f, -200.0f, 300.0f));
                Shaders::VisibilityConstants after = darkCameraAt(osg::Vec3f(150.0f, -200.0f, 300.0f));
                after.mFrame = 5000;

                // The raw frame behind the same sixteen frames, so it reads the lamp lists the turned one read
                // and draws its lamps alike (`weighLampStrata`).
                shoot(floor.mScene, floor.mTextures, before, sSize, filteredRun(16, 3000, false));
                Frame turned = shoot(floor.mScene, floor.mTextures, after, sSize,
                    { .mFilter = true, .mAntilag = false, .mSetScene = false });
                shoot(floor.mScene, floor.mTextures, before, sSize, filteredRun(16, 3000, false));
                Frame raw = shoot(floor.mScene, floor.mTextures, after, sSize, { .mSetScene = false });
                return std::pair{ std::move(turned), std::move(raw) };
            };

            // How many of the values stand further from the raw frame's than a half rounds by, 2^-11 of
            // a value, with room for one more rounding: a filtered frame reads its channels back at the
            // width a shown frame keeps radiance in, where the raw frame was composed before storing.
            const auto apart = [](const Frame& turned, const Frame& raw) {
                std::size_t count = 0;
                for (std::size_t value = 0; value < raw.mRadiance.size(); ++value)
                    if (value % 4 != 3
                        && std::abs(turned.at(value) - raw.at(value)) > std::abs(raw.at(value)) * 0x1p-10f + 1e-7f)
                        ++count;
                return count;
            };

            const auto [smoothTurned, smoothRaw] = turnedAndRaw(smooth);
            const auto [roughTurned, roughRaw] = turnedAndRaw(rough);
            ASSERT_GT(smoothRaw.mean(1), 0.0f) << "a floor that reflects nothing proves nothing";
            ASSERT_GT(roughRaw.mean(1), 0.0f) << "a floor that reflects nothing proves nothing";

            EXPECT_EQ(apart(smoothTurned, smoothRaw), 0u) << "the sharper lobe drops its history";
            EXPECT_GT(apart(roughTurned, roughRaw), 0u) << "the rough lobe keeps its history";

            // Measured at 35, 35 and 30% of the raw frame's error against 1 024 frames. **64 frames are
            // reference enough**: against them each error moves by 0.0007 at most, and in each channel
            // by under a tenth of the 0.004 to 0.021 between the two.
            const Shaders::VisibilityConstants after = darkCameraAt(osg::Vec3f(150.0f, -200.0f, 300.0f));
            const Frame roughReference = shoot(rough.mScene, rough.mTextures, after, sSize, { .mFrames = 64 });
            for (std::size_t channel = 0; channel < 3; ++channel)
                EXPECT_LE(roughTurned.errorFrom(roughReference, channel), roughRaw.errorFrom(roughReference, channel))
                    << "channel " << channel << ": what the rough lobe kept is no worse than a raw frame";
        }

        /// A sharp lobe's reflection follows a light that goes, before a still eye (ReBLUR's responsive
        /// accumulation, `SPECULAR_RESPONSIVE_ROUGHNESS`). The metal floor under its four lamps for forty
        /// filtered frames, then the lamps go: each frame keeps `1 - 1 / n` of the last, `n` the frames the
        /// history holds, so four frames on the floor holds `(1 - 1 / n)⁴` of its light. At a roughness of
        /// 5/255 the cap is `32 · lerp(0.0194, 1, smoothstep(0.0784)) = 1.17`, held at three, leaving
        /// `(2/3)⁴ = 0.1975`; at one, thirty-two frames, `(31/32)⁴ = 0.8807`.
        TEST_F(RtxVisibilityTest, aSharpLobesReflectionFollowsALightThatGoesBeforeAStillEye)
        {
            const auto left = [&](std::uint8_t roughness) {
                GlossyFloor floor(roughness);
                const Shaders::VisibilityConstants camera = darkCameraAt(osg::Vec3f(0.0f, -200.0f, 300.0f));
                const Frame lit = shoot(floor.mScene, floor.mTextures, camera, sSize, filteredRun(40, 6000, false));

                floor.mScene.clearPlacement();
                const Frame dark = shoot(floor.mScene, floor.mTextures, camera, sSize,
                    Shot{ .mFrames = 4,
                        .mAverage = false,
                        .mFirstFrame = 6040,
                        .mFilter = true,
                        .mAntilag = false,
                        .mSetScene = false });
                EXPECT_GT(lit.mean(1), 0.0f) << "a floor that reflects nothing proves nothing";
                return dark.mean(1) / lit.mean(1);
            };

            EXPECT_NEAR(left(5), 16.0f / 81.0f, 1e-3f) << "the sharp floor dragged its lamps";
            EXPECT_NEAR(left(255), std::pow(31.0f / 32.0f, 4.0f), 1e-3f) << "the rough floor lost its history";
        }

        /// A glossy floor follows a sky whose light halves (`historyclamp.comp`). The metal floor at half
        /// roughness under a grey sky and no lamp, filtered for 64 still frames, then 30 more under the sky at
        /// half its light: the lobe reflects the sky alone, so the new level is exactly half the old one.
        TEST_F(RtxVisibilityTest, aGlossyFloorFollowsASkyWhoseLightHalves)
        {
            for (const bool antilag : { true, false })
            {
                GlossyFloor floor(128);
                floor.mScene.clearPlacement();
                Shaders::VisibilityConstants camera = darkCameraAt(osg::Vec3f(0.0f, -200.0f, 300.0f));
                camera.mSkyHorizon = osg::Vec3f(0.6f, 0.6f, 0.6f);
                camera.mSkyZenith = camera.mSkyHorizon;
                camera.mAmbientFromSky = 1.0f;
                const Frame before
                    = shoot(floor.mScene, floor.mTextures, camera, sSize, filteredRun(64, 7000, antilag));
                ASSERT_GT(before.mean(1), 0.0f) << "a floor that reflects nothing proves nothing";

                camera.mSkyHorizon *= 0.5f;
                camera.mSkyZenith *= 0.5f;
                const Frame after = shoot(floor.mScene, floor.mTextures, camera, sSize,
                    Shot{ .mFrames = 30,
                        .mAverage = false,
                        .mFirstFrame = 7064,
                        .mFilter = true,
                        .mAntilag = antilag,
                        .mSetScene = false });
                const float share = after.mean(1) / (0.5f * before.mean(1));
                if (antilag)
                    EXPECT_LT(share, 1.1f) << "the clamp did not follow the sky down";
                else
                    EXPECT_GT(share, 1.1f) << "the history followed the sky without the clamp, so this proves nothing";
            }
        }

        /// **A specular map's blue occludes the sky the lobe brings back**, by Lagarde's specular occlusion through
        /// Jimenez's bounce at the lobe's own reflectance (`occludedLobe`). The rough metal floor under a grey sky and
        /// no lamp, one raw frame open and one at a blue of 64: the lobe's channel holds the bounce's light alone, and
        /// the occluded floor draws the paths the open one drew, since the lobe's chance is the open lobe's, so every
        /// pixel's light falls by one factor. At a roughness of one Lagarde's exponent is `2^-17`, which keeps the
        /// visibility within 1.1e-5 of the map's 64/255 at every cosine, so the factor stands between its values at a
        /// grazing eye and a straight one, `indirectVisibility` of each at the grey metal's F0, its base colour's
        /// 128/255 (`describeTexel` lays a texel undecoded): 0.42010. 1e-5 of it for the float steps the two frames'
        /// light took apart.
        ///
        /// **And not the lamps it reflects**, which are direct light: the same floor under its four lamps and a black
        /// sky, where the bounce brings nothing back and the lobe's channel holds the lamps' alone, to the bit.
        TEST_F(RtxVisibilityTest, aSpecularMapsBlueOccludesTheSkyItsLobeReflectsAndNotItsLamps)
        {
            Shaders::VisibilityConstants camera = darkCameraAt(osg::Vec3f(0.0f, -200.0f, 300.0f));
            camera.mSkyHorizon = osg::Vec3f(0.6f, 0.6f, 0.6f);
            camera.mSkyZenith = camera.mSkyHorizon;
            camera.mAmbientFromSky = 1.0f;

            const auto lobeOf = [&](std::uint8_t open) {
                GlossyFloor floor(255, 255, open);
                floor.mScene.clearPlacement();
                EXPECT_GT(shoot(floor.mScene, floor.mTextures, camera, sSize).mHits, 0u);
                std::vector<float> lobe;
                mProbe.readChannel(Channel::Specular, lobe);
                return lobe;
            };
            const std::vector<float> open = lobeOf(255);
            const std::vector<float> occluded = lobeOf(64);
            ASSERT_EQ(open.size(), occluded.size());

            const float visibility = 64.0f / 255.0f;
            const float reflectance = 128.0f / 255.0f;
            const float least
                = Shaders::indirectVisibility(Shaders::specularOcclusion(0.0f, visibility, 1.0f), reflectance);
            const float most
                = Shaders::indirectVisibility(Shaders::specularOcclusion(1.0f, visibility, 1.0f), reflectance);
            EXPECT_LT(most, 0.5f) << "an occlusion this weak would hide a factor taken twice";

            std::size_t lit = 0;
            for (std::size_t value = 0; value < open.size(); value += 4)
                for (std::size_t channel = 0; channel < 3; ++channel)
                {
                    if (!(open[value + channel] > 0.0f))
                        continue;
                    ++lit;
                    const float factor = occluded[value + channel] / open[value + channel];
                    EXPECT_GE(factor, least * (1.0f - 1e-5f)) << "value " << value + channel;
                    EXPECT_LE(factor, most * (1.0f + 1e-5f)) << "value " << value + channel;
                }
            EXPECT_GT(lit, open.size() / 2) << "a floor that reflects nothing proves nothing";

            const auto lampsOf = [&](std::uint8_t open) {
                const GlossyFloor floor(255, 255, open);
                EXPECT_GT(
                    shoot(floor.mScene, floor.mTextures, darkCameraAt(osg::Vec3f(0.0f, -200.0f, 300.0f)), sSize).mHits,
                    0u);
                std::vector<float> lobe;
                mProbe.readChannel(Channel::Specular, lobe);
                return lobe;
            };
            const std::vector<float> lamps = lampsOf(255);
            EXPECT_GT(std::ranges::max(lamps), 0.0f) << "a floor the lamps leave dark proves nothing";
            EXPECT_EQ(lampsOf(64), lamps);
        }

        /// A replacer's speckled reflectance stays sharp under the glossy filter's history, which holds the
        /// lobe's light per unit of its specular albedo. A metal floor whose base colour, and so its F0, is a
        /// checker of single texels (230 and 30, three pixels a square) at one roughness under a grey sky: the
        /// light its lobe reflects is the sky's, alike on both squares, so the checker is the albedo alone.
        /// Sixteen still frames filtered, then eight steps of 2.5 units sideways (three eighths of a pixel), each
        /// one more filtered frame, every step resampling the history bilinearly, against 64 unfiltered frames
        /// at the last place. With the history kept whole the checker blurs into it.
        TEST_F(RtxVisibilityTest, aSpeckledReflectanceStaysSharpUnderTheGlossyHistory)
        {
            SceneIdentities identities;
            constexpr std::uint32_t extent = 256;
            std::vector<std::uint8_t> checker(std::size_t{ extent } * extent * 4, 255);
            for (std::uint32_t y = 0; y < extent; ++y)
                for (std::uint32_t x = 0; x < extent; ++x)
                    for (std::size_t channel = 0; channel < 3; ++channel)
                        checker[(std::size_t{ y } * extent + x) * 4 + channel] = (x + y) % 2 == 0 ? 230 : 30;
            TestTexture base;
            paintFlat(base, extent, checker, "checker");
            base.mData.mSlot = TextureIndex(0);
            constexpr std::array<std::uint8_t, 4> sMetalTexel{ 255, 128, 255, 255 };
            const std::array<TextureData, 2> textures{ base.mData, describeTexel(sMetalTexel, TextureIndex(1)) };

            SceneDesc scene(identities);
            const std::array positions = sheetAt(4000.0f, 0.0f);
            const MeshIndex mesh = Testing::addMesh(
                scene, MeshArrays{ .mPositions = positions, .mTexCoords = sQuadUv, .mIndices = sQuadIndices });
            const TextureIndex diffuse = scene.textures().add(VFS::Path::NormalizedView("checker.dds"));
            const TextureIndex map = scene.textures().add(
                VFS::Path::NormalizedView("checker_spec.dds"), TextureWrap::Repeat, TextureEncoding::Data);
            scene.addInstance(MeshInstance{
                .mMesh = mesh, .mMaterial = scene.addMaterial(Material{ .mDiffuse = diffuse, .mSpecular = map }) });

            const auto cameraAt = [](float across) {
                Shaders::VisibilityConstants camera = Testing::makeCamera(osg::Vec3f(across, -200.0f, 300.0f),
                    osg::Vec3f(across, 0.0f, 0.0f), 60.0f, sSize, sSize, 100000.0f);
                camera.mSkyHorizon = osg::Vec3f(0.5f, 0.5f, 0.5f);
                camera.mSkyZenith = osg::Vec3f(0.5f, 0.5f, 0.5f);
                camera.mSun.mIrradiance = osg::Vec3f();
                camera.mAmbientFromSky = 1.0f;
                return camera;
            };

            constexpr std::uint32_t steps = 8;
            constexpr float step = 2.5f;
            shoot(scene, textures, cameraAt(0.0f), sSize, filteredRun(16, 3000));
            Frame filtered;
            for (std::uint32_t at = 1; at <= steps; ++at)
            {
                Shaders::VisibilityConstants camera = cameraAt(step * static_cast<float>(at));
                camera.mFrame = 3015 + at;
                filtered = shoot(scene, textures, camera, sSize, { .mFilter = true, .mSetScene = false });
            }

            Shaders::VisibilityConstants last = cameraAt(step * static_cast<float>(steps));
            const Frame reference = shoot(scene, textures, last, sSize, { .mFrames = 64, .mSetScene = false });
            last.mFrame = 5000;
            const Frame raw = shoot(scene, textures, last, sSize, { .mSetScene = false });

            for (std::size_t channel = 0; channel < 3; ++channel)
            {
                const float rawError = raw.errorFrom(reference, channel);
                const float filteredError = filtered.errorFrom(reference, channel);
                ASSERT_GT(rawError, 0.0f) << "a raw frame with no noise proves nothing";
                EXPECT_LT(filteredError, rawError * 0.2f)
                    << "channel " << channel << ": raw " << rawError << ", filtered " << filteredError;
            }
        }
    }
}
