#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

#include <gtest/gtest.h>

#include <osg/Math>
#include <osg/Matrixf>
#include <osg/Vec2f>
#include <osg/Vec3f>
#include <osg/Vec4f>

#include <apps/components_tests/rtx/support/geometry.hpp>
#include <apps/components_tests/rtx/support/testcamera.hpp>
#include <apps/components_tests/rtx/support/testtexture.hpp>
#include <components/rtx/common/index.hpp>
#include <components/rtx/frame/surfaceview.hpp>
#include <components/rtx/image/texturedata.hpp>
#include <components/rtx/image/textureencoding.hpp>
#include <components/rtx/image/texturewrap.hpp>
#include <components/rtx/renderer/channel.hpp>
#include <components/rtx/scene/light.hpp>
#include <components/rtx/scene/material.hpp>
#include <components/rtx/scene/mesh.hpp>
#include <components/rtx/scene/scenedesc.hpp>
#include <components/rtx/scene/sceneidentities.hpp>
#include <components/rtx/scene/sprite.hpp>
#include <components/rtx/scene/surface.hpp>
#include <components/rtx/shaders/gbuffer.h>
#include <components/rtx/shaders/look.h>
#include <components/rtx/shaders/scene.h>
#include <components/rtx/shaders/visibility.h>
#include <components/vfs/pathutil.hpp>

#include "fixture.hpp"

namespace Rtx::Testing
{
    namespace
    {
        constexpr std::uint32_t sSize = 64;

        /// A grey pane at half its opacity, the whole frame wide, 200 units in front of an eye at the
        /// origin, with nothing behind it but a black sky — and four lamps of four colours a hundred
        /// units in front of it. The lamps' one draw a pixel, weighed by its luminance, is the whole
        /// of the pane's noise, and the pane is the whole of the frame's light.
        struct PaneUnderLamps
        {
            SceneDesc mScene;

            /// The pane's slot, which a test moves it by.
            PlacementIndex mPane;
        };

        /// The four lamps of four colours a hundred units in front of a pane `away` units ahead.
        void addLampsBefore(SceneDesc& scene, float away)
        {
            const std::array<std::pair<osg::Vec2f, osg::Vec3f>, 4> lamps{ {
                { osg::Vec2f(-100.0f, -100.0f), osg::Vec3f(4000.0f, 0.0f, 0.0f) },
                { osg::Vec2f(100.0f, -100.0f), osg::Vec3f(0.0f, 4000.0f, 0.0f) },
                { osg::Vec2f(-100.0f, 100.0f), osg::Vec3f(0.0f, 0.0f, 4000.0f) },
                { osg::Vec2f(100.0f, 100.0f), osg::Vec3f(4000.0f, 4000.0f, 0.0f) },
            } };
            for (const auto& [place, intensity] : lamps)
                scene.addLight(Light{
                    .mPosition = osg::Vec3f(place.x(), away - 100.0f, place.y()),
                    .mIntensity = intensity,
                    .mReach = 500.0f,
                });
        }

        PaneUnderLamps paneUnderLamps(SceneIdentities& identities)
        {
            constexpr float away = 200.0f;

            SceneDesc scene(identities);
            const PlacementIndex pane
                = addPane(scene, uprightQuadAt(4000.0f, away), osg::Vec4f(0.5f, 0.5f, 0.5f, 0.5f));
            addLampsBefore(scene, away);

            return PaneUnderLamps{ .mScene = std::move(scene), .mPane = pane };
        }

        /// How far one rounding of a pane's light to a half moves the frame composed from it, at most. The pane
        /// filter keeps the light over the albedo, `x`, rounded at random by under one step: ten bits of
        /// fraction put a step at `2^-10 x` or under, a subnormal's at `2^-24`. The composite multiplies by an
        /// albedo of one at most, so the room is `2^-10` of the composed value or `2^-24`; its two float
        /// roundings are `2^-24` of the value each, `2^-14` of the room, so `2^-12` more leaves twice theirs.
        float roundingRoomOf(float composed)
        {
            return std::max(std::abs(composed) * 0x1p-10f, 0x1p-24f) * (1.0f + 0x1p-12f);
        }

        /// An eye at `eye` looking along +Y, under a black sky with no sun and no ambient.
        Shaders::VisibilityConstants darkEyeAt(const osg::Vec3f& eye)
        {
            Shaders::VisibilityConstants camera
                = Testing::makeCamera(eye, eye + osg::Vec3f(0.0f, 100.0f, 0.0f), 60.0f, sSize, sSize, 100000.0f);
            Testing::unlit(camera);
            return camera;
        }

        /// Over a still eye the pane filter is the mean of its frames. Sixteen frames filtered from an empty
        /// history against the same sixteen averaged unfiltered. Under sixteen frames the blend's weight is one
        /// over the count, so the history is the running mean exactly, to the rounding of its halves
        /// (`halfRoundedMeanError`); a half is rounded at random with no bias, so the frame's light stands
        /// within four deviations of that error's mean over the 4096 pixels, which are drawn apart. Nothing
        /// behind the pane has light, so the whole difference from the last raw frame is the pane filter's.
        TEST_F(RtxVisibilityTest, overAStillEyeThePaneFilterIsTheMeanOfItsFrames)
        {
            SceneIdentities identities;
            const SceneDesc scene = paneUnderLamps(identities).mScene;
            Shaders::VisibilityConstants camera = darkEyeAt(osg::Vec3f());

            const Frame averaged = shoot(scene, {}, camera, sSize, { .mFrames = 16, .mFirstFrame = 2000 });
            const Frame filtered = shoot(scene, {}, camera, sSize, filteredRun(16, 2000, false));

            camera.mFrame = 2015;
            const Frame raw = shoot(scene, {}, camera, sSize);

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

        /// A pane's first filtered frame is the frame the trace composes, to one rounding of a half
        /// (`roundingRoomOf`): the pane filter starts its mean at the frame's own light, rounded at random to
        /// the half it keeps, and the composite multiplies it back by the albedo the trace divided it by. A
        /// pane whose albedo no half holds (`(0.3, 0.37, 0.41)` at 0.43, a red of 0.129 that a half holds as
        /// 0.12890625 at the least) under the four lamps against the black sky, so the pane is every pixel.
        TEST_F(RtxVisibilityTest, aPanesFirstFilteredFrameIsTheComposedFrame)
        {
            SceneIdentities identities;
            SceneDesc scene(identities);
            addPane(scene, uprightQuadAt(4000.0f, 200.0f), osg::Vec4f(0.3f, 0.37f, 0.41f, 0.43f));
            addLampsBefore(scene, 200.0f);
            Shaders::VisibilityConstants camera = darkEyeAt(osg::Vec3f());
            camera.mFrame = 2000;

            const Frame composed = shoot(scene, {}, camera, sSize);
            const Frame filtered = shoot(scene, {}, camera, sSize, filteredRun(1, 2000));
            ASSERT_GT(composed.mean(0), 0.0f) << "a pane that is lit by nothing proves nothing";
            for (std::size_t value = 0; value < composed.mRadiance.size(); ++value)
                ASSERT_LT(std::abs(filtered.at(value) - composed.at(value)), roundingRoomOf(composed.at(value)))
                    << "value " << value << ": composed " << composed.at(value) << ", filtered " << filtered.at(value);
        }

        /// A pane follows an ambient whose light halves (`historyclamp.comp`). The grey pane at half its opacity
        /// before the black sky, lit by a grey ambient and no lamp (what a layer is lit by at the end of its
        /// path, `pathEnd`), filtered for 64 still frames, then 30 more under half the ambient: the pane is the
        /// whole of every pixel and linear in the ambient, so the new level is exactly half the old one.
        TEST_F(RtxVisibilityTest, aPaneFollowsAnAmbientWhoseLightHalves)
        {
            for (const bool antilag : { true, false })
            {
                SceneIdentities identities;
                SceneDesc scene(identities);
                addPane(scene, uprightQuadAt(4000.0f, 200.0f), osg::Vec4f(0.5f, 0.5f, 0.5f, 0.5f));
                Shaders::VisibilityConstants camera = darkEyeAt(osg::Vec3f());
                camera.mAmbient = osg::Vec3f(0.6f, 0.6f, 0.6f);
                const Frame before = shoot(scene, {}, camera, sSize, filteredRun(64, 7000, antilag));
                ASSERT_GT(before.mean(1), 0.0f) << "a pane that is lit by nothing proves nothing";

                camera.mAmbient *= 0.5f;
                const Frame after = shoot(scene, {}, camera, sSize,
                    Shot{ .mFrames = 30,
                        .mAverage = false,
                        .mFirstFrame = 7064,
                        .mFilter = true,
                        .mAntilag = antilag,
                        .mSetScene = false });
                const float share = after.mean(1) / (0.5f * before.mean(1));
                if (antilag)
                    EXPECT_LT(share, 1.05f) << "the clamp did not follow the ambient down";
                else
                    EXPECT_GT(share, 1.05f)
                        << "the history followed the ambient without the clamp, so this proves nothing";
            }
        }

        /// A jittered still's history is registered at the pixel's centre: a mean of many jittered samples
        /// stands for the pixel and is fetched at `at + 0.5 + motion`, never at this frame's jitter against the
        /// last. Over a still eye that jitters, sixteen filtered frames are the mean of the same sixteen, as an
        /// unjittered still's are, to the rounding of their halves: twice a frame, the filter's and the clamp's
        /// (`halfRoundedMeanError`). Fetched at the jitter's offset, every frame would resample the history
        /// between neighbours and an edge would blur by a share of the raw frame's error, over ten times what
        /// the halves allow.
        ///
        /// The edge is in the light and not in the pane, which fills the frame, so every pixel's history is its
        /// own surface's whatever the jitter: one lamp 100 units behind the eye and a two-sided blocker fifty
        /// behind it whose edge stands 0.3 units right of the axis, casting the shadow's edge
        /// `0.3 · 300 / 50` = 1.8 units right of it on the pane 200 ahead. A column is `2 · 200 tan 30° / 64` =
        /// 3.608 units there, so the edge runs half a pixel into column 32, which the jitter lights on some
        /// frames and shadows on others.
        TEST_F(RtxVisibilityTest, aJitteredStillsPaneHistoryIsRegisteredAtThePixelsCentre)
        {
            SceneIdentities identities;
            constexpr float away = 200.0f;
            SceneDesc scene(identities);
            addPane(scene, uprightQuadAt(4000.0f, away), osg::Vec4f(0.5f, 0.5f, 0.5f, 0.5f));
            const MaterialIndex blocker
                = scene.addMaterial(Material{ .mDiffuseColour = osg::Vec3f(0.5f, 0.5f, 0.5f), .mTwoSided = true });
            addQuad(scene, uprightQuadAt(1000.0f, -50.0f, osg::Vec2f(-1000.0f + 0.3f, 0.0f)), blocker);
            scene.addLight(Light{
                .mPosition = osg::Vec3f(0.0f, -100.0f, 0.0f),
                .mIntensity = osg::Vec3f(4000.0f, 4000.0f, 4000.0f),
                .mReach = 500.0f,
            });

            Shaders::VisibilityConstants camera = darkEyeAt(osg::Vec3f());
            Shot averagedShot{ .mFrames = 16, .mFirstFrame = 3000 };
            averagedShot.mJitter = true;
            Shot filteredShot = filteredRun(16, 3000);
            filteredShot.mJitter = true;
            const Frame averaged = shoot(scene, {}, camera, sSize, averagedShot);
            const Frame filtered = shoot(scene, {}, camera, sSize, filteredShot);

            camera.mFrame = 3015;
            Shot rawShot;
            rawShot.mJitter = true;
            const Frame raw = shoot(scene, {}, camera, sSize, rawShot);

            const float rawError = raw.errorFrom(averaged, 0);
            const float filteredError = filtered.errorFrom(averaged, 0);
            const float rounding = halfRoundedMeanError(averaged.rootMeanSquare(0), rawError, 16, 2);
            ASSERT_GT(rawError, rounding * 10.0f) << "the jitter moves the edge's column between frames";
            EXPECT_LT(filteredError, rounding) << "raw " << rawError << ", filtered " << filteredError;
            EXPECT_NEAR(filtered.mean(0), averaged.mean(0), 4.0f * rounding / static_cast<float>(sSize))
                << "the history keeps its light";
        }

        /// A pane's history is its own, and goes where the pane goes. Sixteen filtered frames of the pane, then
        /// the next frame with the pane moved behind the eye and the history kept:
        ///
        /// - with a second pane a hundred units behind it, which stood still, `heldSurfaceMatches` says the
        ///   history is another surface's, and the frame is that frame's raw one to one rounding of a half
        ///   (`roundingRoomOf`): none of the first pane's light carries over, and none is lost;
        /// - alone, the frame is black: nothing of the pane is left standing.
        TEST_F(RtxVisibilityTest, aPanesHistoryIsItsOwnAndGoesWhereThePaneGoes)
        {
            Shaders::VisibilityConstants camera = darkEyeAt(osg::Vec3f());
            camera.mFrame = 2016;

            const auto goneAfterSixteen = [&](bool another, bool filtered) {
                SceneIdentities identities;
                PaneUnderLamps lit = paneUnderLamps(identities);
                if (another)
                    addPane(lit.mScene, uprightQuadAt(4000.0f, 300.0f), osg::Vec4f(0.5f, 0.5f, 0.5f, 0.5f));
                shoot(lit.mScene, {}, camera, sSize, filteredRun(16, 2000));
                lit.mScene.placements().move(
                    lit.mPane, WorldTransform(osg::Matrixf::translate(0.0f, -1000.0f, 0.0f)), Stander::Walk);
                return shoot(lit.mScene, {}, camera, sSize, { .mFilter = filtered, .mSetScene = false });
            };

            const Frame raw = goneAfterSixteen(true, false);
            const Frame filtered = goneAfterSixteen(true, true);
            ASSERT_GT(raw.mean(0), 0.0f) << "a pane that shows nothing proves nothing";
            for (std::size_t value = 0; value < raw.mRadiance.size(); ++value)
                EXPECT_LT(std::abs(filtered.at(value) - raw.at(value)), roundingRoomOf(raw.at(value)))
                    << "value " << value << " carried the old pane's light: raw " << raw.at(value) << ", filtered "
                    << filtered.at(value);

            const Frame gone = goneAfterSixteen(false, true);
            for (std::size_t channel = 0; channel < 3; ++channel)
                EXPECT_EQ(gone.mean(channel), 0.0f) << "channel " << channel << " kept the pane's light";
        }

        /// A pane the eye walks toward keeps its history. Ten units nearer the pane 200 ahead: the pane's own
        /// channel carries the step in distance, `frame.cpp`'s arithmetic at 190 units,
        /// `sqrt(200² + 2 (190a)²) - 190 sqrt(1 + 2a²)` = 9.9992 for `a = tan 30° / 64`, and the history,
        /// matched at the distance it was measured from, carries sixteen frames across it. Matched at this
        /// frame's distance the step is past the plane tolerance, `ACCUMULATE_PLANE` of the frustum's side 190
        /// units out (2.2 units), and the history is another surface's.
        TEST_F(RtxVisibilityTest, aPaneTheEyeWalksTowardKeepsItsHistory)
        {
            SceneIdentities identities;
            const SceneDesc scene = paneUnderLamps(identities).mScene;
            const Shaders::VisibilityConstants before = darkEyeAt(osg::Vec3f());
            Shaders::VisibilityConstants after = darkEyeAt(osg::Vec3f(0.0f, 10.0f, 0.0f));

            const Frame averaged = shoot(scene, {}, after, sSize, { .mFrames = 16, .mFirstFrame = 3000 });

            after.mFrame = 2016;
            const Frame raw = shoot(scene, {}, after, sSize);

            shoot(scene, {}, before, sSize, filteredRun(16, 2000));
            const Frame filtered = shoot(scene, {}, after, sSize, { .mFilter = true, .mSetScene = false });

            std::vector<float> paneMotion;
            mProbe.readChannel(Channel::PaneMotion, paneMotion);
            EXPECT_NEAR(paneMotion[centreOf(sSize) * 4 + 2], 9.9992f, 0.01f) << "the pane came ten units nearer";

            for (std::size_t channel = 0; channel < 3; ++channel)
            {
                const float rawError = raw.errorFrom(averaged, channel);
                const float filteredError = filtered.errorFrom(averaged, channel);
                EXPECT_LT(filteredError, rawError * 0.5f)
                    << "channel " << channel << ": raw " << rawError << ", filtered " << filteredError;
            }
        }

        /// **A specular map's blue leaves a pane's lamps and its albedo alone**: `CHANNEL_PANE` holds a
        /// pane's direct light beside its fill, and `CHANNEL_PANE_ALBEDO` multiplies both. Under no ambient,
        /// only the lamps are in it, and a closed map and an open one draw them to the bit.
        TEST_F(RtxVisibilityTest, aSpecularMapsBlueLeavesAPanesLampsAndAlbedoAlone)
        {
            SceneIdentities identities;
            struct Read
            {
                std::vector<float> mPane;
                std::vector<float> mAlbedo;
            };
            const auto under = [&](std::uint8_t blue) {
                constexpr std::array<std::uint8_t, 4> baseTexel{ 128, 128, 128, 255 };
                const std::array<std::uint8_t, 4> mapTexel{ 0, 128, blue, 255 };
                const std::array<TextureData, 2> textures{ describeTexel(baseTexel, TextureIndex(0)),
                    describeTexel(mapTexel, TextureIndex(1)) };

                SceneDesc scene(identities);
                addLampsBefore(scene, 200.0f);
                const TextureIndex diffuse = scene.textures().add(VFS::Path::NormalizedView("pane.dds"));
                const TextureIndex map = scene.textures().add(
                    VFS::Path::NormalizedView("pane_spec.dds"), TextureWrap::Repeat, TextureEncoding::Data);
                scene.addInstance(MeshInstance{ .mMesh = addQuadMesh(scene, uprightQuadAt(4000.0f, 200.0f)),
                    .mMaterial = scene.addMaterial(Material{
                        .mDiffuse = diffuse, .mSpecular = map, .mOpacity = 0.5f, .mAlphaMode = AlphaMode::Blend }) });

                shoot(scene, textures, darkEyeAt(osg::Vec3f()), sSize);
                Read read;
                mProbe.readChannel(Channel::Pane, read.mPane);
                mProbe.readChannel(Channel::PaneAlbedo, read.mAlbedo);
                return read;
            };

            const Read open = under(255);
            const Read closed = under(0);
            const std::size_t centre = centreValueOf(sSize);
            EXPECT_GT(open.mPane[centre], 0.0f) << "a pane that no lamp reaches proves nothing";
            EXPECT_EQ(closed.mPane, open.mPane);
            EXPECT_EQ(closed.mAlbedo, open.mAlbedo);
        }

        /// A pane's lobe is composed and not filtered: the pane filter keeps a layer's history whole over every
        /// turn of the view, which a reflection does not survive. A metal pane at half its opacity under the
        /// four lamps: a metal has no diffuse half and the black sky lights nothing, so what the pane sends is
        /// its lobe alone. `CHANNEL_PANE` holds nought at every pixel, and sixteen frames through the filters
        /// end on the frame the trace composed itself, to the rounding of the shown width.
        TEST_F(RtxVisibilityTest, aPanesLobeIsComposedAndNotFiltered)
        {
            SceneIdentities identities;
            constexpr std::array<std::uint8_t, 4> sBaseTexel{ 128, 128, 128, 255 };
            constexpr std::array<std::uint8_t, 4> sMetalTexel{ 255, 128, 255, 255 };
            const std::array<TextureData, 2> textures{ describeTexel(sBaseTexel, TextureIndex(0)),
                describeTexel(sMetalTexel, TextureIndex(1)) };

            SceneDesc scene(identities);
            addLampsBefore(scene, 200.0f);
            const TextureIndex diffuse = scene.textures().add(VFS::Path::NormalizedView("pane.dds"));
            const TextureIndex map = scene.textures().add(
                VFS::Path::NormalizedView("pane_spec.dds"), TextureWrap::Repeat, TextureEncoding::Data);
            const MaterialIndex metal = scene.addMaterial(
                Material{ .mDiffuse = diffuse, .mSpecular = map, .mOpacity = 0.5f, .mAlphaMode = AlphaMode::Blend });
            scene.addInstance(
                MeshInstance{ .mMesh = addQuadMesh(scene, uprightQuadAt(4000.0f, 200.0f)), .mMaterial = metal });

            Shaders::VisibilityConstants camera = darkEyeAt(osg::Vec3f());
            const Frame filtered = shoot(scene, textures, camera, sSize, filteredRun(16, 2000));

            std::vector<float> pane;
            mProbe.readChannel(Channel::Pane, pane);
            for (std::size_t value = 0; value < pane.size(); ++value)
                ASSERT_EQ(value % 4 == 3 ? 0.0f : pane[value], 0.0f)
                    << "value " << value << " of a pane with no diffuse half";

            // Nor is that nought divided by one: what puts it back is held at `PANE_ALBEDO_FLOOR`
            // from below, as a half rounds it, `2^-11` of the value.
            std::vector<float> paneAlbedo;
            mProbe.readChannel(Channel::PaneAlbedo, paneAlbedo);
            for (std::size_t value = 0; value < paneAlbedo.size(); ++value)
            {
                if (value % 4 == 3)
                    continue;
                ASSERT_NEAR(paneAlbedo[value], Shaders::PANE_ALBEDO_FLOOR, Shaders::PANE_ALBEDO_FLOOR * 0x1p-11f)
                    << "value " << value << " of a pane with no diffuse half";
            }

            camera.mFrame = 2015;
            const Frame raw = shoot(scene, textures, camera, sSize, { .mSetScene = false });
            ASSERT_GT(raw.mean(1), 0.0f) << "a pane that reflects nothing proves nothing";
            for (std::size_t value = 0; value < raw.mRadiance.size(); ++value)
            {
                if (value % 4 == 3)
                    continue;
                ASSERT_LE(std::abs(filtered.at(value) - raw.at(value)), std::abs(raw.at(value)) * 0x1p-10f + 1e-7f)
                    << "value " << value;
            }
        }

        /// The pane channel says which eye drew its layer, as the surface channel does: the distance with the
        /// arms' flag in its sign (`packSurfaceDistance`), which the pane filter rebuilds the layer's ray
        /// through. A pane 100 units ahead fills the frame; the ray through the centre pixel, half a pixel off
        /// the axis each way, meets it at `100 sqrt(1 + 2a²)` = 100.0081 for `a = tan 30° / 64`. Drawn on the
        /// arms the channel reads that distance negated; in the world, as it is.
        TEST_F(RtxVisibilityTest, thePaneChannelSaysWhichEyeDrewTheLayer)
        {
            const Shaders::VisibilityConstants camera = darkEyeAt(osg::Vec3f());
            for (const InstanceClass kind : { InstanceClass::Static, InstanceClass::FirstPerson })
            {
                SceneIdentities identities;
                SceneDesc scene(identities);
                addPane(scene, uprightQuadAt(4000.0f, 100.0f), osg::Vec4f(0.5f, 0.5f, 0.5f, 0.5f), 1.0f, false, kind);
                shoot(scene, {}, camera, sSize);

                std::vector<float> surface;
                mProbe.readChannel(Channel::PaneSurface, surface);
                const float distance = surface[centreOf(sSize) * 2 + 1];
                const bool arms = kind == InstanceClass::FirstPerson;
                EXPECT_NEAR(distance, arms ? -100.0081f : 100.0081f, 0.001f) << "arms " << arms;
            }
        }

        /// A pane seen at a grazing angle keeps its history while the eye walks over it. A glass floor twenty
        /// units under the eye fills the lower half of the frame, from forty units out to two thousand at the
        /// row under the horizon, under four lamps along it; the eye walks ten units along it. A history texel
        /// stands a row from where the pixel's surface stood, and a row is from 3% farther along the ray at the
        /// bottom of the frame to twice as far under the horizon: a test on the distance along the ray refuses
        /// the far floor's history, and the plane test (`heldSurfaceMatches`) takes it, the texel's point lying
        /// in the floor. The filtered frame stands under 0.45 of the raw frame's error from the average at the
        /// new eye, over the whole floor and its far half alone.
        TEST_F(RtxVisibilityTest, aGrazingPaneKeepsItsHistoryWhileTheEyeWalksOverIt)
        {
            SceneIdentities identities;
            SceneDesc scene(identities);
            addPane(scene, sheetAt(4000.0f, -20.0f), osg::Vec4f(0.5f, 0.5f, 0.5f, 0.5f));
            const std::array<std::pair<float, osg::Vec3f>, 4> lamps{ {
                { 100.0f, osg::Vec3f(4000.0f, 0.0f, 0.0f) },
                { 300.0f, osg::Vec3f(0.0f, 4000.0f, 0.0f) },
                { 800.0f, osg::Vec3f(0.0f, 0.0f, 40000.0f) },
                { 1600.0f, osg::Vec3f(40000.0f, 40000.0f, 0.0f) },
            } };
            for (const auto& [ahead, intensity] : lamps)
                scene.addLight(Light{
                    .mPosition = osg::Vec3f(0.0f, ahead, 40.0f),
                    .mIntensity = intensity,
                    .mReach = 4000.0f,
                });

            const Shaders::VisibilityConstants before = darkEyeAt(osg::Vec3f());
            Shaders::VisibilityConstants after = darkEyeAt(osg::Vec3f(0.0f, 10.0f, 0.0f));

            const Frame averaged = shoot(scene, {}, after, sSize, { .mFrames = 16, .mFirstFrame = 3000 });

            after.mFrame = 2016;
            const Frame raw = shoot(scene, {}, after, sSize);

            shoot(scene, {}, before, sSize, filteredRun(16, 2000));
            const Frame filtered = shoot(scene, {}, after, sSize, { .mFilter = true, .mSetScene = false });

            // The far half of the floor: the rows between the horizon and the floor's middle row.
            const auto farError = [&](const Frame& frame, std::size_t channel) {
                float squares = 0.0f;
                std::size_t counted = 0;
                for (std::size_t row = sSize / 2; row < sSize * 3 / 4; ++row)
                    for (std::size_t column = 0; column < sSize; ++column)
                    {
                        const std::size_t value = (row * sSize + column) * 4 + channel;
                        const float difference = frame.mRadiance[value] - averaged.mRadiance[value];
                        squares += difference * difference;
                        ++counted;
                    }
                return std::sqrt(squares / static_cast<float>(counted));
            };

            for (std::size_t channel = 0; channel < 3; ++channel)
            {
                ASSERT_GT(averaged.mean(channel), 0.0f) << "channel " << channel << ": a dark floor proves nothing";
                const float rawError = raw.errorFrom(averaged, channel);
                const float filteredError = filtered.errorFrom(averaged, channel);
                EXPECT_LT(filteredError, rawError * 0.45f)
                    << "channel " << channel << ": raw " << rawError << ", filtered " << filteredError;
                EXPECT_LT(farError(filtered, channel), farError(raw, channel) * 0.45f)
                    << "channel " << channel << ": the far floor, raw " << farError(raw, channel) << ", filtered "
                    << farError(filtered, channel);
            }
        }

        /// A pane is reprojected by its own motion and not by the surface's behind it. The eye steps four units
        /// along +X past the pane 200 ahead, the sky behind it. By `frame.cpp`'s arithmetic a point 200 units
        /// off moves `4 · 32 / tan 30° / 200` = 1.1085 pixels here; the sky moves nought. The pane's own channel
        /// says the first, the pixel's motion the second, and the history, fetched from where the pane stood,
        /// carries sixteen frames across the step: the filtered frame stands under half the raw frame's error
        /// from the average at the new eye. The pane is the whole of the frame's light, so the upscaler's
        /// reactive mask is how far apart the two motions stand, past `MISMOVED_FULL` and so at
        /// `UPSCALE_MASK_CEILING`, 0.9, which eight bits store as 229/255; and nought for the eye standing still.
        TEST_F(RtxVisibilityTest, aPaneIsReprojectedByItsOwnMotionAndNotTheSurfacesBehindIt)
        {
            SceneIdentities identities;
            const SceneDesc scene = paneUnderLamps(identities).mScene;
            const Shaders::VisibilityConstants before = darkEyeAt(osg::Vec3f());
            Shaders::VisibilityConstants after = darkEyeAt(osg::Vec3f(4.0f, 0.0f, 0.0f));

            const Frame averaged = shoot(scene, {}, after, sSize, { .mFrames = 16, .mFirstFrame = 3000 });

            after.mFrame = 2016;
            const Frame raw = shoot(scene, {}, after, sSize);

            // Jittered, as every frame an upscaler takes is: the jitter is no motion, and must mark
            // nothing.
            Shot still = filteredRun(16, 2000);
            still.mJitter = true;
            shoot(scene, {}, before, sSize, still);
            const std::size_t centre = centreOf(sSize);
            std::vector<float> masks;
            mProbe.readChannel(Channel::UpscaleMasks, masks);
            EXPECT_EQ(*std::max_element(masks.begin(), masks.end()), 0.0f)
                << "an eye standing still moves nothing apart";

            const Frame filtered = shoot(scene, {}, after, sSize, { .mFilter = true, .mSetScene = false });
            mProbe.readChannel(Channel::UpscaleMasks, masks);
            EXPECT_EQ(masks[centre * 2], 229.0f / 255.0f) << "the pane moved a pixel apart from the sky behind it";
            EXPECT_EQ(masks[centre * 2 + 1], 0.0f) << "no water stands anywhere";

            std::vector<float> paneMotion;
            mProbe.readChannel(Channel::PaneMotion, paneMotion);
            std::vector<float> motion;
            mProbe.readChannel(Channel::Motion, motion);
            EXPECT_NEAR(paneMotion[centre * 4], 1.1085f, 0.02f) << "the pane's own step";
            EXPECT_NEAR(paneMotion[centre * 4 + 1], 0.0f, 0.02f);
            EXPECT_NEAR(motion[centre * 4], 0.0f, 0.02f) << "the sky behind it";

            for (std::size_t channel = 0; channel < 3; ++channel)
            {
                const float rawError = raw.errorFrom(averaged, channel);
                const float filteredError = filtered.errorFrom(averaged, channel);
                EXPECT_LT(filteredError, rawError * 0.5f)
                    << "channel " << channel << ": raw " << rawError << ", filtered " << filteredError;
            }
        }

        /// **A layer that lies on the solid behind it is the solid's paint** (`liesOn`): the grey wall under a pane
        /// of (0.125, 0.375, 0.875) at half its opacity a unit in front of it is lit as a wall of the mix, `0.5 · 0.5
        /// + 0.5 · c` = (0.3125, 0.4375, 0.6875), to the float — every one of them a half, as the paint is stored —
        /// its light and its bounce the wall's and no layer over it. Shown, the mix encodes to `1.055 x^(1/2.4) -
        /// 0.055`: 0.59479, 0.69258 and 0.84750, bytes 152, 177 and 216.
        ///
        /// **And a layer in front of it stays a layer**: a grey pane at half its opacity thirty units off, over the
        /// painted wall and over the wall of the mix, draws the same frame, so the layers' stage stops at the paint
        /// and lays the pane over what is behind it.
        ///
        /// **Near and parallel, and neither alone**: the pane at 3.9 units folds and at 4.1 stands a layer, past
        /// `DECAL_GAP_MOST`; a small one a unit off, turned five degrees about the vertical, folds at the centre,
        /// `cos 5°` = 0.9962, and turned ten, 0.9848, under `DECAL_PLANES_AGREE`, stands a layer.
        TEST_F(RtxVisibilityTest, aLayerLyingOnTheSolidBehindItIsTheSolidsPaint)
        {
            SceneIdentities identities;
            const osg::Vec3f bright(2.0f, 2.0f, 2.0f);
            const Shaders::VisibilityConstants camera = wallCamera(sSize, bright);
            const osg::Vec4f paint(0.125f, 0.375f, 0.875f, 0.5f);
            const auto painted = [&](float gap, float halfExtent = 200.0f, float turn = 0.0f) {
                SceneDesc scene(identities);
                addQuad(scene, sWallQuad);
                std::array<osg::Vec3f, 4> decal = uprightQuadAt(halfExtent, 0.0f);
                const osg::Matrixf placed
                    = osg::Matrixf::rotate(osg::DegreesToRadians(turn), osg::Vec3f(0.0f, 0.0f, 1.0f))
                    * osg::Matrixf::translate(0.0f, -gap, 0.0f);
                for (osg::Vec3f& corner : decal)
                    corner = corner * placed;
                addPane(scene, decal, paint);
                return scene;
            };

            SceneDesc mixed(identities);
            addQuad(mixed, sWallQuad,
                mixed.addMaterial(Material{ .mDiffuseColour = osg::Vec3f(0.3125f, 0.4375f, 0.6875f) }));
            EXPECT_EQ(shoot(painted(1.0f), {}, camera, sSize).mRadiance, shoot(mixed, {}, camera, sSize).mRadiance)
                << "a decal lit as the wall it lies on, and no layer over it";

            const std::array<osg::Vec3f, 4> front = uprightQuadAt(200.0f, -30.0f);
            const osg::Vec4f glass(0.5f, 0.5f, 0.5f, 0.5f);
            SceneDesc paintedBehind = painted(1.0f);
            addPane(paintedBehind, front, glass);
            addPane(mixed, front, glass);
            const std::vector<float> overMixed = shoot(mixed, {}, camera, sSize).mRadiance;
            EXPECT_EQ(shoot(paintedBehind, {}, camera, sSize).mRadiance, overMixed)
                << "a pane over the paint drawn over the wall of the mix";
            SceneDesc bareBehind(identities);
            addQuad(bareBehind, sWallQuad);
            addPane(bareBehind, front, glass);
            EXPECT_NE(shoot(bareBehind, {}, camera, sSize).mRadiance, overMixed) << "and the paint is in it";

            const Shot shown{ .mShow = SurfaceView::Albedo };
            const auto centre = [&](const SceneDesc& scene) {
                const Frame frame = shoot(scene, {}, camera, sSize, shown);
                const std::size_t at = centreValueOf(sSize);
                return std::array<std::uint8_t, 3>{ frame.byte(at), frame.byte(at + 1), frame.byte(at + 2) };
            };
            constexpr std::array<std::uint8_t, 3> folded{ 152, 177, 216 };
            EXPECT_EQ(centre(painted(3.9f)), folded) << "within the gap";
            EXPECT_NE(centre(painted(4.1f)), folded) << "past the gap a layer";
            EXPECT_EQ(centre(painted(1.0f, 10.0f, 5.0f)), folded) << "turned five degrees";
            EXPECT_NE(centre(painted(1.0f, 10.0f, 10.0f)), folded) << "turned ten degrees a layer";
        }

        /// A layer past the layers' own rays takes the fill by what the air sees of it (`seenInAirOf`), in a scene
        /// with no puff as in one with: the air casts its ambient ray wherever a see-through instance is placed, a
        /// lit puff or none (`Shaders::AIR_LIGHTS`). Six white half panes five units apart stand in front of an
        /// eye in a box, under a room's fill of one and nothing else, so the four past `PANE_RAY_LAYERS` are lit
        /// out of the froxels. The same box with a lit sprite a unit across behind the eye, which no ray meets
        /// and no pixel shows, draws the same frame: cast for a lit puff alone, the ray left the layers of the
        /// scene with none the whole fill.
        ///
        /// **And the ray is what shades them**: in a box thirty-five to a side every ray of the fill meets a wall
        /// inside its reach (the box's diagonal, `70 sqrt(3)` = 121.2, under `ROOM_FILL_REACH`), and in one four
        /// hundred to a side the walls stand past it from every pane, so the centre pixel is the brighter there.
        TEST_F(RtxVisibilityTest, aLayerPastItsOwnRaysTakesTheFillTheAirSeesWithNoPuffInTheScene)
        {
            ASSERT_EQ(Shaders::ROOM_FILL_REACH, 140.0f) << "the boxes below are sized against a reach of 140";
            ASSERT_EQ(Shaders::PANE_RAY_LAYERS, 2u) << "six panes put four past the layers lit by rays";

            SceneIdentities identities;
            constexpr std::array<std::uint8_t, 4> white{ 255, 255, 255, 255 };
            const std::array<TextureData, 1> textures{ describeTexel(white) };
            Shaders::VisibilityConstants camera = darkEyeAt(osg::Vec3f());
            camera.mAmbientFromSky = 0.0f;
            camera.mAmbient = osg::Vec3f(1.0f, 1.0f, 1.0f);

            const auto boxed = [&](float half, bool puff) {
                SceneDesc scene(identities);
                const TextureIndex cut = scene.textures().add(VFS::Path::NormalizedView("sprite.dds"));
                for (const float side : { -half, half })
                {
                    addQuad(scene, uprightQuadAt(half, side));
                    addQuad(scene, sheetAt(half, side));
                    const std::array<osg::Vec3f, 4> wall{ osg::Vec3f(side, -half, -half), osg::Vec3f(side, half, -half),
                        osg::Vec3f(side, half, half), osg::Vec3f(side, -half, half) };
                    addQuad(scene, wall);
                }
                for (const float away : { 5.0f, 10.0f, 15.0f, 20.0f, 25.0f, 30.0f })
                    addPane(scene, uprightQuadAt(20.0f, away), osg::Vec4f(1.0f, 1.0f, 1.0f, 0.5f), 1.0f, true);
                if (puff)
                {
                    const std::array<Sprite, 1> sprites{ Sprite{ .mPosition = osg::Vec3f(0.0f, -20.0f, 0.0f),
                        .mRadius = 0.5f,
                        .mColour = osg::Vec3f(1.0f, 1.0f, 1.0f),
                        .mAlpha = 1.0f } };
                    scene.addEmitter(sprites, EmitterSpec{ .mTexture = cut, .mBlend = BlendKind::Over });
                }
                return shoot(scene, textures, camera, sSize);
            };

            const Frame close = boxed(35.0f, false);
            EXPECT_EQ(close.mRadiance, boxed(35.0f, true).mRadiance)
                << "a lit puff out of sight changed the layers' light";

            const std::size_t centre = centreValueOf(sSize);
            const Frame open = boxed(400.0f, false);
            ASSERT_GT(open.at(centre), 0.01f) << "the fill did not reach the panes at all";
            EXPECT_LT(close.at(centre), open.at(centre)) << "walls inside the fill's reach took none of it";
        }
    }
}
