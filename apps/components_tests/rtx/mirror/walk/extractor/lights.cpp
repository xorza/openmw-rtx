#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <span>

#include <gtest/gtest.h>

#include <osg/Array>
#include <osg/BlendFunc>
#include <osg/GL>
#include <osg/Geometry>
#include <osg/Group>
#include <osg/Image>
#include <osg/Material>
#include <osg/Matrix>
#include <osg/MatrixTransform>
#include <osg/Matrixd>
#include <osg/Node>
#include <osg/Referenced>
#include <osg/StateAttribute>
#include <osg/StateSet>
#include <osg/Uniform>
#include <osg/UserDataContainer>
#include <osg/Vec3f>
#include <osg/Vec4f>
#include <osg/ref_ptr>
#include <osgParticle/ParticleSystem>

#include <apps/components_tests/rtx/support/graph.hpp>
#include <apps/components_tests/rtx/support/graphlight.hpp>
#include <apps/components_tests/rtx/support/image.hpp>
#include <components/esm3/loadligh.hpp>
#include <components/rtx/mirror/reading/extractionstats.hpp>
#include <components/rtx/mirror/reading/lightbuilder.hpp>
#include <components/rtx/mirror/walk/sceneextractor.hpp>
#include <components/rtx/scene/light.hpp>
#include <components/rtx/scene/material.hpp>
#include <components/rtx/scene/mesh.hpp>
#include <components/rtx/scene/scenedesc.hpp>
#include <components/rtx/scene/sceneidentities.hpp>
#include <components/rtx/scene/sceneorigin.hpp>
#include <components/rtx/shaders/scene.h>
#include <components/sceneutil/lampbody.hpp>
#include <components/sceneutil/lightcommon.hpp>
#include <components/sceneutil/lightmanager.hpp>
#include <components/sceneutil/lightutil.hpp>
#include <components/sceneutil/material.hpp>
#include <components/sceneutil/stableidentity.hpp>

#include "fixture.hpp"

namespace Rtx::Testing
{
    namespace
    {
        /// What a white lamp of radius 100 radiates once `makeLight` has derived it: the square of the
        /// radius by a quarter of pi, 7853.98, and white decodes to one.
        ///
        /// **Formed as `makeLight` forms it, not written down**, because the pulse's peak is held against it
        /// exactly: a six-digit literal sat two thousandths under the walk's float, and the phase (the light's
        /// id, so test order) decided whether a sample on the peak read over the bound.
        const float sWhiteLampAtHundred = 100.0f * 100.0f * (0.25f * Shaders::PI);

        /// A light is sized by the radius the content states, and not by the cut-off the rasterizer
        /// lights with where the two differ.
        ///
        /// `Animation::setLightEffect` widens a glow light's cut-off threefold and states its own
        /// radius beside it: a glow of a hundred is a lamp of radius 100, reaching
        /// `100 * 2 + 128 = 328` with an intensity of `100^2 * 0.25 * pi = 7853.98` on white. A
        /// magic bolt's light is the game's sixty-six and nothing else, reaching `66 * 2 + 128 =
        /// 260`, whatever area its spell covers: the burst's own glow lights that.
        ///
        /// **And each answers to the class of what it hangs under**, as the rasterizer's light
        /// manager collects a light only where its cull reaches: the glow under no stated class is
        /// a static's, and the bolt under an actor is the actor's.
        TEST_F(RtxSceneExtractorTest, aLightIsSizedByTheRadiusTheContentStates)
        {
            constexpr osg::Node::NodeMask sActor = 1u << 3;
            mExtractor.setClassMask(Rtx::InstanceClass::Actor, sActor);

            osg::ref_ptr<SceneUtil::LightSource> glow = makeLightSource(300.0f, osg::Vec4f(1, 1, 1, 1));
            glow->setSourceRadius(100.0f);

            osg::ref_ptr<SceneUtil::LightSource> bolt = makeLightSource(66.0f, osg::Vec4f(1, 1, 1, 1));
            osg::ref_ptr<osg::Group> actor = new osg::Group;
            actor->setNodeMask(sActor);
            actor->addChild(bolt);

            osg::ref_ptr<osg::Group> lit = new osg::Group;
            lit->addChild(glow);
            lit->addChild(actor);
            walk(*lit);

            ASSERT_EQ(mScene.lights().size(), 2u);
            const std::span<const Rtx::Light> lights = mScene.lights();
            EXPECT_NEAR(lights[0].mReach, 328.0f, 0.01f);
            EXPECT_FLOAT_EQ(lights[0].mIntensity.x(), sWhiteLampAtHundred);
            EXPECT_NEAR(lights[1].mReach, 260.0f, 0.01f) << "the bolt's own sixty-six";

            EXPECT_EQ(lights[0].mTraits, Shaders::lightTraits(Shaders::LIGHT_LAMP, Shaders::MASK_STATIC));
            EXPECT_EQ(lights[1].mTraits, Shaders::lightTraits(Shaders::LIGHT_LAMP, Shaders::MASK_ACTOR));
        }

        /// A magic effect's glowing sheets light the world as one fill lamp of their own size and
        /// colour, and nothing outside an effect does.
        ///
        /// The sheet: a unit quad under `SRC_ALPHA, ONE`, its map every texel (255, 128, 0) at full
        /// alpha — (1, 0.21586, 0) in light — a white tint at half opacity, and the white ambient
        /// the game gives an effect over a white material ambient, which is a glow of one. So it
        /// radiates `1 * 0.5 * 8 = 4` red and `0.21586 * 0.5 * 8 = 0.86342` green per unit of
        /// area. Stood at (1000, 0, 0) a hundred times its size, its box runs from (1000, 0, 0)
        /// to (1100, 100, 0): a ball at (1050, 50, 0) fifty wide, and a lamp of `2 * pi * 2500 =
        /// 15,708` times the radiance by the gain of four — 251,327 red and 54,254 green —
        /// reaching sixteen radii.
        ///
        /// Beside it, under the same root, a sheet that blends over — blood — adds nothing; and
        /// the same glowing quad stood outside any effect is a glow the walk does not read.
        TEST_F(RtxSceneExtractorTest, anEffectsGlowingSheetsLightTheWorldAsOneLamp)
        {
            constexpr osg::Node::NodeMask sEffect = 1u << 1;

            osg::ref_ptr<osg::Image> map = Testing::makeImage("textures/vfx_fireball01.tga", 2, 2);
            for (std::size_t texel = 0; texel < 4; ++texel)
            {
                map->data()[texel * 4] = 255;
                map->data()[texel * 4 + 1] = 128;
                map->data()[texel * 4 + 2] = 0;
                map->data()[texel * 4 + 3] = 255;
            }

            const auto makeSheet = [&](GLenum destination) {
                osg::ref_ptr<osg::Geometry> quad = makeQuad();
                osg::StateSet& state = *quad->getOrCreateStateSet();
                paint(state, *map);
                state.setAttributeAndModes(new osg::BlendFunc(GL_SRC_ALPHA, destination), osg::StateAttribute::ON);
                state.addUniform(new osg::Uniform("sun.ambient", osg::Vec4f(1.0f, 1.0f, 1.0f, 1.0f)));

                SceneUtil::Material& material = colours(state);
                material.setDiffuse(osg::Vec4f(1.0f, 1.0f, 1.0f, 0.5f));
                material.setAmbient(osg::Vec4f(1.0f, 1.0f, 1.0f, 1.0f));
                return quad;
            };

            osg::ref_ptr<osg::Group> effect = new osg::Group;
            effect->setNodeMask(sEffect);
            effect->addChild(makeSheet(GL_ONE));
            effect->addChild(makeSheet(GL_ONE_MINUS_SRC_ALPHA));

            osg::ref_ptr<osg::MatrixTransform> stood = new osg::MatrixTransform(
                osg::Matrix::scale(100.0, 100.0, 100.0) * osg::Matrix::translate(1000.0, 0.0, 0.0));
            stood->addChild(effect);
            stood->addChild(makeSheet(GL_ONE));

            mExtractor.setClassMask(Rtx::InstanceClass::Effect, sEffect);
            const ExtractionStats stats = walk(*stood);

            EXPECT_EQ(stats.mLights, 1u);
            ASSERT_EQ(mScene.lights().size(), 1u);
            const Rtx::Light& lamp = mScene.lights().front();
            EXPECT_NEAR(lamp.mIntensity.x(), 251327.0f, 4.0f);
            EXPECT_NEAR(lamp.mIntensity.y(), 54254.0f, 4.0f);
            EXPECT_FLOAT_EQ(lamp.mIntensity.z(), 0.0f);
            EXPECT_EQ(lamp.mPosition, osg::Vec3f(1050.0f, 50.0f, 0.0f));
            EXPECT_FLOAT_EQ(lamp.mSourceRadius, 50.0f);
            EXPECT_EQ(lamp.mClearance, lamp.mSourceRadius);
            EXPECT_FLOAT_EQ(lamp.mReach, 800.0f);
            EXPECT_EQ(lamp.mTraits, Shaders::lightTraits(Shaders::LIGHT_FILL, Shaders::MASK_EFFECT))
                << "a fill, the effect's";

            // The map was averaged once and every sheet that adds reads that mean, the one
            // outside the effect included, which lights nothing with it.
            ASSERT_EQ(mScene.materials().getRows().size(), 3u);
            for (const Rtx::Material& worn : mScene.materials().getRows())
            {
                if (worn.isAdditive())
                {
                    EXPECT_NEAR(worn.mDiffuseMean.y(), 0.21586f, 1e-5f);
                }
            }

            // The next frame reads the same lamp, and a walk that meets no effect reads none.
            mScene.clearPlacement();
            walk(*stood);
            ASSERT_EQ(mScene.lights().size(), 1u);
            EXPECT_NEAR(mScene.lights().front().mIntensity.x(), 251327.0f, 4.0f);

            mScene.clearPlacement();
            walk(*makeSheet(GL_ONE));
            EXPECT_TRUE(mScene.lights().empty());

            // **About the scene's origin, as everything a walk describes anew is**: from the corner a tile east
            // of the world's own the same ball stands 8,192 less along x.
            mScene.clearPlacement();
            mScene.setOrigin(SceneOrigin::nearest(Misc::WorldPosition(8192.0, 0.0, 0.0)));
            walk(*stood);
            ASSERT_EQ(mScene.lights().size(), 1u);
            EXPECT_EQ(mScene.lights().front().mPosition, osg::Vec3f(-7142.0f, 50.0f, 0.0f));
            EXPECT_FLOAT_EQ(mScene.lights().front().mSourceRadius, 50.0f);
        }

        /// A magic effect's flames light the world as the effect's lamp too, read after the walk
        /// with the other emitters, and an effect the game hung a light on — a bolt in flight —
        /// is lit by that light alone.
        ///
        /// The flames: the plume of `fixture.hpp`, scaled by two and stood at x = 100, drawn
        /// with a map every texel (255, 128, 0) at full alpha — (1, 0.21586, 0) in light, which is
        /// the mean. One sprite of radius 6, colour (1, 0.5, 0.25) decoded to (1, 0.21404, 0.05088)
        /// at a quarter of alpha, and one of radius 2, white and whole. Each is `r^2 * alpha` of
        /// `mean * colour`: `9 * (1, 0.046203, 0)` and `4 * (1, 0.21586, 0)`, summed
        /// `(13, 1.27927, 0)`; the disc's pi and `SUNLIT_WHITE`'s `8 / pi` leave eight, and the
        /// gain four, so the lamp is `(416, 40.937, 0)`, at the emitter's own ball — (100, 0, 12)
        /// and 8 wide, as `particles.cpp` measures it — reaching sixteen radii.
        ///
        /// The same plume under a root that also carries a light of 66 is one light, the game's:
        /// a lamp of `66^2 * 0.25 * pi = 3421.2` on white, reaching `66 * 2 + 128 = 260`, and no
        /// glow beside it. And the plume outside any effect is a flame the walk lights nothing
        /// with.
        ///
        /// **Under `ONE, ONE` the lamp is the map's mean read whole**, as a sheet's is: the same
        /// flames over a map at half alpha, whose mean premultiplied is half of (1, 0.21586, 0) and
        /// read whole is all of it. Both sprites are whole under that blend, so the sum is
        /// `36 * (1, 0.046203, 0) + 4 * (1, 0.21586, 0) = (40, 2.526748, 0)` and the lamp is
        /// `(1280, 80.856, 0)`; read premultiplied it was half that.
        TEST_F(RtxSceneExtractorTest, anEffectsFlamesLightTheWorldAsItsLampUnlessTheGameLitIt)
        {
            constexpr osg::Node::NodeMask sEffect = 1u << 1;

            osg::ref_ptr<osg::Image> map = Testing::makeImage("textures/vfx_fireglow.tga", 2, 2);
            for (std::size_t texel = 0; texel < 4; ++texel)
            {
                map->data()[texel * 4] = 255;
                map->data()[texel * 4 + 1] = 128;
                map->data()[texel * 4 + 2] = 0;
                map->data()[texel * 4 + 3] = 255;
            }

            const Plume flames = makePlume(
                osg::Matrix::scale(2.0, 2.0, 2.0) * osg::Matrix::translate(100.0, 0.0, 0.0), /*additive=*/true, map);
            emit(*flames.mParticles, osg::Vec3f(0.0f, 0.0f, 5.0f), 3.0f, osg::Vec4f(1.0f, 0.5f, 0.25f, 0.5f));
            emit(*flames.mParticles, osg::Vec3f(0.0f, 0.0f, 9.0f), 1.0f, osg::Vec4f(1.0f, 1.0f, 1.0f, 1.0f));

            osg::ref_ptr<osg::Group> effect = new osg::Group;
            effect->setNodeMask(sEffect);
            effect->addChild(flames.mRoot);

            mExtractor.setClassMask(Rtx::InstanceClass::Effect, sEffect);
            ExtractionStats stats = walk(*effect);

            EXPECT_EQ(stats.mLights, 1u);
            EXPECT_EQ(stats.mEmitters, 1u);
            ASSERT_EQ(mScene.lights().size(), 1u);
            const Rtx::Light& lamp = mScene.lights().front();
            EXPECT_NEAR(lamp.mIntensity.x(), 416.0f, 1e-2f);
            EXPECT_NEAR(lamp.mIntensity.y(), 40.937f, 1e-2f);
            EXPECT_FLOAT_EQ(lamp.mIntensity.z(), 0.0f);
            EXPECT_EQ(lamp.mPosition, osg::Vec3f(100.0f, 0.0f, 12.0f));
            EXPECT_FLOAT_EQ(lamp.mSourceRadius, 8.0f);
            EXPECT_EQ(lamp.mClearance, lamp.mSourceRadius);
            EXPECT_FLOAT_EQ(lamp.mReach, 128.0f);
            EXPECT_EQ(Shaders::lightFill(lamp.mTraits), 1.0f);

            {
                osg::ref_ptr<osg::Image> half = Testing::makeImage("textures/vfx_fireglow_half.tga", 2, 2);
                for (std::size_t texel = 0; texel < 4; ++texel)
                {
                    half->data()[texel * 4] = 255;
                    half->data()[texel * 4 + 1] = 128;
                    half->data()[texel * 4 + 2] = 0;
                    half->data()[texel * 4 + 3] = 128;
                }

                const Plume whole = makePlume(
                    osg::Matrix::scale(2.0, 2.0, 2.0) * osg::Matrix::translate(100.0, 0.0, 0.0), true, half);
                whole.mRoot->getOrCreateStateSet()->setAttributeAndModes(
                    new osg::BlendFunc(osg::BlendFunc::ONE, osg::BlendFunc::ONE), osg::StateAttribute::ON);
                emit(*whole.mParticles, osg::Vec3f(0.0f, 0.0f, 5.0f), 3.0f, osg::Vec4f(1.0f, 0.5f, 0.25f, 0.5f));
                emit(*whole.mParticles, osg::Vec3f(0.0f, 0.0f, 9.0f), 1.0f, osg::Vec4f(1.0f, 1.0f, 1.0f, 1.0f));

                osg::ref_ptr<osg::Group> wholeEffect = new osg::Group;
                wholeEffect->setNodeMask(sEffect);
                wholeEffect->addChild(whole.mRoot);

                mScene.clearPlacement();
                walk(*wholeEffect);
                ASSERT_EQ(mScene.lights().size(), 1u);
                EXPECT_NEAR(mScene.lights().front().mIntensity.x(), 1280.0f, 1e-1f)
                    << "a flame that adds whole lit by its mean premultiplied";
                EXPECT_NEAR(mScene.lights().front().mIntensity.y(), 80.856f, 1e-2f);
            }

            osg::ref_ptr<osg::Group> bolt = new osg::Group;
            bolt->setNodeMask(sEffect);
            bolt->addChild(flames.mRoot);
            bolt->addChild(makeLightSource(66.0f, osg::Vec4f(1, 1, 1, 1)));

            mScene.clearPlacement();
            stats = walk(*bolt);
            EXPECT_EQ(stats.mLights, 1u);
            ASSERT_EQ(mScene.lights().size(), 1u);
            EXPECT_NEAR(mScene.lights().front().mIntensity.x(), 3421.2f, 0.1f) << "the bolt's own, and no glow";
            EXPECT_NEAR(mScene.lights().front().mReach, 260.0f, 0.01f);
            EXPECT_EQ(Shaders::lightFill(mScene.lights().front().mTraits), 0.0f);

            mScene.clearPlacement();
            stats = walk(*flames.mRoot);
            EXPECT_EQ(stats.mEmitters, 1u);
            EXPECT_TRUE(mScene.lights().empty()) << "a flame outside an effect lights nothing";

            // An effect stated under an actor under an effect is the outer one's: one glow, whose
            // lamp is the flames' own as above.
            constexpr osg::Node::NodeMask sActor = 1u << 2;
            mExtractor.setClassMask(Rtx::InstanceClass::Actor, sActor);
            osg::ref_ptr<osg::Group> inner = new osg::Group;
            inner->setNodeMask(sEffect);
            inner->addChild(flames.mRoot);
            osg::ref_ptr<osg::Group> actor = new osg::Group;
            actor->setNodeMask(sActor);
            actor->addChild(inner);
            osg::ref_ptr<osg::Group> outer = new osg::Group;
            outer->setNodeMask(sEffect);
            outer->addChild(actor);

            mScene.clearPlacement();
            stats = walk(*outer);
            EXPECT_EQ(stats.mLights, 1u);
            ASSERT_EQ(mScene.lights().size(), 1u);
            EXPECT_NEAR(mScene.lights().front().mIntensity.x(), 416.0f, 1e-2f) << "the flames' glow, once";
        }

        /// **What the walk asks a `LightSource` is what it radiates, and of what it hangs on only its kind.**
        ///
        /// `getEmpty` means the model this light hangs on has no geometry — a rasterizer's reason to skip
        /// drawing one, not a statement that the light is off — and a `LIGH` whose mesh is empty still burns
        /// as brightly, a lamp with no body (`Shaders::LIGHT_BODILESS`). And the diffuse alone is not a light's
        /// colour: `Animation::setLightEffect` puts a glow light's whole colour in the ambient, so a
        /// Light spell read that way lit nothing at all.
        TEST_F(RtxSceneExtractorTest, aLightIsMirroredForWhatItRadiatesRatherThanForWhatItHangsOn)
        {
            osg::ref_ptr<SceneUtil::LightSource> lamp = makeLightSource(100.0f, osg::Vec4f(1, 1, 1, 1));

            // The flag the game sets on a light whose model draws nothing. It says nothing about
            // whether the light is lit.
            osg::ref_ptr<SceneUtil::LightSource> bare = makeLightSource(100.0f, osg::Vec4f(1, 1, 1, 1));
            bare->setEmpty(true);

            // A glow light: no diffuse at all, and 1.5 of ambient.
            osg::ref_ptr<SceneUtil::LightSource> glow
                = makeLightSource(100.0f, osg::Vec4f(0, 0, 0, 0), osg::Vec4f(1.5f, 1.5f, 1.5f, 1));

            osg::ref_ptr<osg::MatrixTransform> where
                = new osg::MatrixTransform(osg::Matrix::translate(10.0, 20.0, 30.0));
            where->addChild(lamp);
            where->addChild(bare);
            where->addChild(glow);

            const ExtractionStats stats = walk(*where);

            EXPECT_EQ(stats.mLights, 3u);
            ASSERT_EQ(mScene.lights().size(), 3u);

            const std::span<const Rtx::Light> lights = mScene.lights();
            EXPECT_EQ(lights[0].mPosition, osg::Vec3f(10.0f, 20.0f, 30.0f)) << "a light stood somewhere else";
            EXPECT_EQ(lights[1].mPosition, osg::Vec3f(10.0f, 20.0f, 30.0f)) << "a light stood somewhere else";

            EXPECT_NEAR(lights[0].mIntensity.x(), sWhiteLampAtHundred, 0.01f);
            EXPECT_EQ(lights[1].mIntensity, lights[0].mIntensity) << "an empty model dimmed the light hanging on it";
            EXPECT_EQ(lights[1].mReach, lights[0].mReach);
            EXPECT_EQ(lights[1].mSourceRadius, lights[0].mSourceRadius);
            EXPECT_EQ(lights[0].mTraits, Shaders::lightTraits(Shaders::LIGHT_LAMP, Shaders::MASK_STATIC));
            EXPECT_EQ(lights[1].mTraits, Shaders::lightTraits(Shaders::LIGHT_BODILESS, Shaders::MASK_STATIC));

            // The same white lamp and no brighter, although 1.5 of ambient decodes to 2.54, because
            // the ambient is the whole of what it radiates and so it is a Light spell's: stood 64
            // up, inside its bearer. `makeSpellLight` says why.
            EXPECT_EQ(lights[2].mIntensity, lights[0].mIntensity);
            EXPECT_EQ(Shaders::lightFill(lights[2].mTraits), 0.0f);
            EXPECT_EQ(lights[2].mPosition, osg::Vec3f(10.0f, 20.0f, 94.0f)) << "the lamp stands inside the bearer";
            EXPECT_EQ(lights[2].mSourceRadius, lights[0].mSourceRadius);
            EXPECT_EQ(lights[2].mReach, lights[0].mReach);

            EXPECT_EQ(Shaders::lightFill(lights[0].mTraits), 0.0f) << "a lamp with a diffuse is no fill";
            EXPECT_EQ(lights[0].mSourceRadius, 100.0f / 16.0f);

            // **Each about the scene's origin**: from the corner a tile east and two north of the world's own,
            // (8,192, 16,384), the three stand 8,182 west and 16,364 south of it, the spell's 64 up as before.
            mScene.clearPlacement();
            mScene.setOrigin(SceneOrigin::nearest(Misc::WorldPosition(8192.0, 16384.0, 0.0)));
            walk(*where);
            ASSERT_EQ(mScene.lights().size(), 3u);
            EXPECT_EQ(mScene.lights()[0].mPosition, osg::Vec3f(-8182.0f, -16364.0f, 30.0f));
            EXPECT_EQ(mScene.lights()[1].mPosition, osg::Vec3f(-8182.0f, -16364.0f, 30.0f));
            EXPECT_EQ(mScene.lights()[2].mPosition, osg::Vec3f(-8182.0f, -16364.0f, 94.0f));
        }

        /// **A lamp whose model holds nothing drawn is a lamp with no body** (`Shaders::LIGHT_BODILESS`), by the mark
        /// the game leaves on the light it hangs on one (`SceneUtil::addLight`, `LightSource::getEmpty`).
        ///
        /// A group of nothing but its `AttachLight`, as the content's lights with no model stand, against a lantern
        /// whose paper is a quad: one lamp each, of the two kinds. A model of a particle system alone is a body by
        /// the same rule, a flame's. What else the mark leaves alone is
        /// `aLightIsMirroredForWhatItRadiatesRatherThanForWhatItHangsOn`'s.
        TEST_F(RtxSceneExtractorTest, aLampWhoseModelHoldsNothingDrawnIsALampWithNoBody)
        {
            const auto modelOf = [](const osg::ref_ptr<osg::Node>& drawn) {
                osg::ref_ptr<osg::Group> group = new osg::Group;
                if (drawn != nullptr)
                    group->addChild(drawn);
                osg::ref_ptr<osg::MatrixTransform> attach = new osg::MatrixTransform(osg::Matrix::translate(0, 0, 30));
                attach->setName("AttachLight");
                group->addChild(attach);
                return group;
            };
            const auto hung = [](const osg::ref_ptr<osg::Group>& model) {
                ESM::Light record;
                record.mData.mRadius = 100;
                record.mData.mColor = 0x00FFFFFF;
                record.mData.mFlags = 0;
                SceneUtil::addLight(model.get(), SceneUtil::LightCommon(record), sLightMask, /*isExterior=*/false);
                return model;
            };

            const osg::ref_ptr<osg::Group> bare = modelOf(nullptr);
            const osg::ref_ptr<osg::Group> papered = modelOf(makeQuad());
            const osg::ref_ptr<osg::Group> flame = modelOf(new osgParticle::ParticleSystem);
            EXPECT_TRUE(SceneUtil::isEmptyOfBody(*bare));
            EXPECT_FALSE(SceneUtil::isEmptyOfBody(*papered));
            EXPECT_FALSE(SceneUtil::isEmptyOfBody(*flame)) << "a flame of particles is a body";

            walk(*hung(bare));
            ASSERT_EQ(mScene.lights().size(), 1u);
            EXPECT_EQ(
                mScene.lights().front().mTraits, Shaders::lightTraits(Shaders::LIGHT_BODILESS, Shaders::MASK_STATIC));

            mScene.clearPlacement();
            walk(*hung(papered));
            ASSERT_EQ(mScene.lights().size(), 1u);
            EXPECT_EQ(mScene.lights().front().mTraits, Shaders::lightTraits(Shaders::LIGHT_LAMP, Shaders::MASK_STATIC));
        }

        /// **A lamp's shadows open to what glows in its model and no wider**, while its falloff keeps the sixteenth
        /// of its radius: 512 is a source of 32. A lantern whose light hangs 30 up, in a glass 20 by 20 by 24 on a
        /// pole 100 tall beside it, opens to half of 24.
        TEST_F(RtxSceneExtractorTest, aLampsShadowsOpenToWhatGlowsInItsModel)
        {
            const auto box = [](const osg::Vec3f& middle, const osg::Vec3f& size, osg::StateAttribute* material) {
                osg::ref_ptr<osg::Vec3Array> corners = new osg::Vec3Array;
                for (const float z : { -0.5f, 0.5f })
                    for (const float side : { -0.5f, 0.5f })
                        corners->push_back(middle + osg::componentMultiply(size, osg::Vec3f(side, side, z)));
                osg::ref_ptr<osg::Geometry> made = makeQuad();
                made->setVertexArray(corners);
                if (material != nullptr)
                    made->getOrCreateStateSet()->setAttribute(material);
                return made;
            };
            const auto painted = [](const float emission, const float multiplier) {
                return new SceneUtil::Material(SceneUtil::MaterialConfig{
                    .mEmission = osg::Vec4f(emission, 0.0f, 0.0f, 1.0f), .mEmissiveMult = multiplier });
            };
            // Its emission is its vertices' colours, whatever the material states beside them.
            const auto byVertex
                = [&box](const osg::Vec3f& at, const osg::Vec3f& size, osg::Array* colours, const float stated) {
                      osg::ref_ptr<osg::Geometry> made = box(at, size,
                          new SceneUtil::Material(
                              SceneUtil::MaterialConfig{ .mEmission = osg::Vec4f(stated, stated, stated, 1.0f),
                                  .mVertexColorMode = SceneUtil::VertexColorModes::Emission }));
                      made->setColorArray(colours, osg::Array::BIND_PER_VERTEX);
                      return made;
                  };
            const auto oneLit = []<class Colours>(osg::ref_ptr<Colours> colours) {
                colours->back().z() = 1;
                return colours;
            };
            const osg::Vec3f middle(0.0f, 0.0f, 30.0f);
            const osg::Vec3f glass(20.0f, 20.0f, 24.0f);

            struct Hung
            {
                const char* mWhat;
                float mOpens;
                float mHangs = 30.0f;
                osg::Vec3f mGlass{ 20.0f, 20.0f, 24.0f };
                osg::ref_ptr<osg::Geometry> mBeside{};
                float mOwnScale = 1.0f;
                float mPlacedScale = 1.0f;
                bool mLightGone = false;
            };

            osg::ref_ptr<osg::Geometry> hidden = box(middle, osg::Vec3f(4.0f, 4.0f, 4.0f), painted(1.0f, 1.0f));
            hidden->setNodeMask(0);
            osg::ref_ptr<osg::Material> plain = new osg::Material;
            plain->setEmission(osg::Material::FRONT_AND_BACK, osg::Vec4f(0.0f, 0.0f, 1.0f, 1.0f));
            const osg::Vec3f paper(6.0f, 6.0f, 16.0f);
            // Off the light, or the paper would be the smallest shape round it and answer 8 either way.
            const osg::Vec3f clear(0.0f, 0.0f, 40.0f);

            const std::array rows{
                Hung{ .mWhat = "the glass the light hangs in", .mOpens = 12.0f },
                Hung{ .mWhat = "scaled where it is placed", .mOpens = 24.0f, .mPlacedScale = 2.0f },
                Hung{ .mWhat = "scaled by its own root", .mOpens = 18.0f, .mOwnScale = 1.5f },
                Hung{ .mWhat = "paper that glows", .mOpens = 8.0f, .mBeside = box(middle, paper, painted(1.0f, 1.0f)) },
                Hung{ .mWhat = "and by the other material", .mOpens = 8.0f, .mBeside = box(middle, paper, plain) },
                Hung{ .mWhat = "and by its vertices' colours",
                    .mOpens = 8.0f,
                    .mBeside = byVertex(middle + clear, paper, oneLit(osg::ref_ptr(new osg::Vec4Array(4))), 0.0f) },
                Hung{ .mWhat = "and by those of a file that packs them into bytes",
                    .mOpens = 8.0f,
                    .mBeside = byVertex(middle + clear, paper, oneLit(osg::ref_ptr(new osg::Vec4ubArray(4))), 0.0f) },
                Hung{ .mWhat = "vertices painted black, whatever the material states",
                    .mOpens = 12.0f,
                    .mBeside = byVertex(middle + clear, paper, new osg::Vec4Array(4), 1.0f) },
                Hung{ .mWhat = "paper whose glow is multiplied away",
                    .mOpens = 12.0f,
                    .mBeside = box(middle + clear, paper, painted(1.0f, 0.0f)) },
                Hung{ .mWhat = "a wider shape round the glass",
                    .mOpens = 12.0f,
                    .mBeside = box(middle, glass * 2.0f, nullptr) },
                Hung{ .mWhat = "a flat sheet through the light",
                    .mOpens = 12.0f,
                    .mBeside = box(middle, osg::Vec3f(4.0f, 4.0f, 0.0f), nullptr) },
                Hung{ .mWhat = "a shape the file hides", .mOpens = 12.0f, .mBeside = hidden },
                Hung{ .mWhat = "a flame over its stand", .mOpens = 32.0f, .mHangs = 90.0f },
                Hung{ .mWhat = "a glass wider than the flame", .mOpens = 32.0f, .mGlass = glass * 10.0f },
                Hung{ .mWhat = "a marker whose light has gone", .mOpens = 32.0f, .mLightGone = true },
            };
            for (const Hung& row : rows)
            {
                SCOPED_TRACE(row.mWhat);
                const osg::Vec3f own(row.mOwnScale, row.mOwnScale, row.mOwnScale);
                osg::ref_ptr<osg::MatrixTransform> lantern = new osg::MatrixTransform(osg::Matrix::scale(own));
                lantern->addChild(box(osg::Vec3f(40.0f, 0.0f, 50.0f), osg::Vec3f(8.0f, 8.0f, 100.0f), nullptr));
                lantern->addChild(box(middle, row.mGlass, nullptr));
                if (row.mBeside != nullptr)
                    lantern->addChild(row.mBeside);
                osg::ref_ptr<osg::MatrixTransform> attach
                    = new osg::MatrixTransform(osg::Matrix::translate(0.0f, 0.0f, row.mHangs));
                attach->setName("AttachLight");
                lantern->addChild(attach);

                ESM::Light record;
                record.mData.mRadius = 512;
                record.mData.mColor = 0x00FFFFFF;
                record.mData.mFlags = 0;
                SceneUtil::addLight(lantern.get(), SceneUtil::LightCommon(record), sLightMask, /*isExterior=*/false);
                if (row.mLightGone)
                {
                    attach->removeChildren(0, attach->getNumChildren());
                    attach->addChild(makeLightSource(512.0f, osg::Vec4f(1, 1, 1, 1)));
                }

                osg::ref_ptr<osg::MatrixTransform> placed = new osg::MatrixTransform(
                    osg::Matrix::scale(row.mPlacedScale, row.mPlacedScale, row.mPlacedScale));
                placed->addChild(lantern);
                mScene.clearPlacement();
                walk(*placed);
                ASSERT_EQ(mScene.lights().size(), 1u);
                EXPECT_EQ(mScene.lights().front().mSourceRadius, 32.0f) << "the falloff moved with the shadow";
                EXPECT_FLOAT_EQ(mScene.lights().front().mShadowRadius, row.mOpens);
            }
        }

        /// **A light's own model is a lamp body, and nothing else is** (`SceneUtil::LampBody`).
        ///
        /// A lantern as the game hangs one: a group holding the paper, a quad, and an `AttachLight`
        /// node thirty units up, given to `SceneUtil::addLight`, which hangs the light at that node
        /// and marks the group. The walk makes one lamp, standing thirty up where the light hangs,
        /// and the paper is a lamp body although it stands beside that node and not under it. A quad
        /// beside the lantern is none; nor is the model of a negative lamp, whose lamp still takes
        /// light; nor a group whose marker names a light that has gone.
        TEST_F(RtxSceneExtractorTest, aLightsOwnModelIsALampBodyAndNothingElseIs)
        {
            const auto lantern = [](bool negative) {
                osg::ref_ptr<osg::Group> group = new osg::Group;
                group->addChild(makeQuad());
                osg::ref_ptr<osg::MatrixTransform> attach = new osg::MatrixTransform(osg::Matrix::translate(0, 0, 30));
                attach->setName("AttachLight");
                group->addChild(attach);

                ESM::Light record;
                record.mData.mRadius = 100;
                record.mData.mColor = 0x00FFFFFF;
                record.mData.mFlags = negative ? ESM::Light::Negative : 0;
                SceneUtil::addLight(group.get(), SceneUtil::LightCommon(record), sLightMask, /*isExterior=*/false);
                return group;
            };

            osg::ref_ptr<osg::Group> orphan = new osg::Group;
            orphan->addChild(makeQuad());
            {
                osg::ref_ptr<SceneUtil::LightSource> gone = makeLightSource(100.0f, osg::Vec4f(1, 1, 1, 1));
                SceneUtil::LampBody::mark(*orphan, *gone);
            }

            osg::ref_ptr<osg::Group> world = new osg::Group;
            world->addChild(lantern(false));
            world->addChild(makeQuad());
            world->addChild(lantern(true));
            world->addChild(orphan);

            walk(*world);

            const auto rows = mScene.placements().getRows();
            ASSERT_EQ(rows.size(), 4u);
            EXPECT_TRUE(rows[PlacementIndex(0)].mInstance.mLampBody) << "the paper beside the light is its model";
            EXPECT_FALSE(rows[PlacementIndex(1)].mInstance.mLampBody) << "a quad beside the lantern";
            EXPECT_FALSE(rows[PlacementIndex(2)].mInstance.mLampBody) << "a negative lamp's model";
            EXPECT_FALSE(rows[PlacementIndex(3)].mInstance.mLampBody) << "a marker whose light has gone";

            ASSERT_EQ(mScene.lights().size(), 2u) << "one lamp a light, and no second for its marker";
            EXPECT_EQ(mScene.lights()[0].mPosition, osg::Vec3f(0.0f, 0.0f, 30.0f));
            EXPECT_GT(mScene.lights()[0].mIntensity.x(), 0.0f);
            EXPECT_LT(mScene.lights()[1].mIntensity.x(), 0.0f);

            // **A light hung again in the same group marks it again**, in place of the first marker.
            const osg::ref_ptr<SceneUtil::LightSource> again = makeLightSource(100.0f, osg::Vec4f(1, 1, 1, 1));
            SceneUtil::LampBody::mark(*orphan, *again);
            EXPECT_EQ(SceneUtil::LampBody::find(*orphan)->getLight(), again.get());
            EXPECT_EQ(orphan->getUserDataContainer()->getNumUserObjects(), 1u);

            // **The marker leaves the user data slot to its owner**: a stamped root, or the editor's tag
            // on the group it hands `addLight`, keeps what it put there, and the marker is found beside it.
            const osg::ref_ptr<osg::Group> stamped = new osg::Group;
            SceneUtil::StableIdentity::stamp(*stamped, 1);
            SceneUtil::LampBody::mark(*stamped, *again);
            const SceneUtil::StableIdentity* const identity = SceneUtil::StableIdentity::find(*stamped);
            ASSERT_NE(identity, nullptr);
            EXPECT_EQ(identity->getId(), 1u);
            EXPECT_EQ(SceneUtil::LampBody::find(*stamped)->getLight(), again.get());

            const osg::ref_ptr<osg::Group> tagged = new osg::Group;
            const osg::ref_ptr<osg::Referenced> tag = new osg::Referenced;
            tagged->setUserData(tag);
            SceneUtil::LampBody::mark(*tagged, *again);
            EXPECT_EQ(tagged->getUserData(), tag.get());
            EXPECT_EQ(SceneUtil::LampBody::find(*tagged)->getLight(), again.get());
            EXPECT_EQ(SceneUtil::LampBody::find(*world), nullptr);
        }

        TEST_F(RtxSceneExtractorTest, particleEmittersKeepFirstPersonOwnershipWithoutChangingTheirColour)
        {
            constexpr osg::Node::NodeMask sHand = 1u << 3;
            mExtractor.setClassMask(Rtx::InstanceClass::FirstPerson, sHand);
            for (const bool firstPerson : { false, true })
            {
                for (const bool additive : { false, true })
                {
                    const Plume plume = makePlume(osg::Matrix::identity(), additive);
                    emit(*plume.mParticles, osg::Vec3f(), 3.0f, osg::Vec4f(1, 1, 1, 1));
                    osg::ref_ptr<osg::Group> root = new osg::Group;
                    root->setNodeMask(firstPerson ? sHand : (1u << 4));
                    root->addChild(plume.mRoot);
                    mScene.clearPlacement();
                    walk(*root);
                    ASSERT_EQ(mScene.sprites().size(), 1u);
                    EXPECT_EQ(mScene.sprites().front().mColour, osg::Vec3f(1, 1, 1));
                    EXPECT_FLOAT_EQ(mScene.sprites().front().mAlpha, 1.0f);
                    ASSERT_EQ(mScene.emitters().size(), 1u);
                    EXPECT_EQ((mScene.emitters().front().mFlags & Shaders::EMITTER_FIRST_PERSON) != 0u, firstPerson);
                }
            }
        }

        TEST_F(RtxSceneExtractorTest, creatureFlamesShareOneLightUnlessTheCreatureAlreadyHasOne)
        {
            constexpr osg::Node::NodeMask sActor = 1u << 2;
            mExtractor.setClassMask(Rtx::InstanceClass::Actor, sActor);

            osg::ref_ptr<osg::Image> map = Testing::makeImage("textures/creature_flame.tga", 1, 1);
            for (std::size_t channel = 0; channel < 4; ++channel)
                map->data()[channel] = 255;

            const Plume first = makePlume(osg::Matrix::translate(0.0, 0.0, 0.0), true, map);
            const Plume second = makePlume(osg::Matrix::translate(0.0, 0.0, 10.0), true, map);
            emit(*first.mParticles, osg::Vec3f(), 3.0f, osg::Vec4f(1.0f, 0.2f, 0.0f, 1.0f));
            emit(*second.mParticles, osg::Vec3f(), 3.0f, osg::Vec4f(1.0f, 0.2f, 0.0f, 1.0f));

            osg::ref_ptr<osg::Group> actor = new osg::Group;
            actor->setNodeMask(sActor);
            actor->addChild(first.mRoot);
            actor->addChild(second.mRoot);
            walk(*actor);

            ASSERT_EQ(mScene.lights().size(), 1u);
            const Rtx::Light shared = mScene.lights().front();
            EXPECT_EQ(shared.mTraits, Shaders::lightTraits(Shaders::LIGHT_FILL, Shaders::MASK_ACTOR));

            // The same flames under an effect are the same lamp: a creature's are not priced apart.
            constexpr osg::Node::NodeMask sEffect = 1u << 5;
            mExtractor.setClassMask(Rtx::InstanceClass::Effect, sEffect);
            actor->setNodeMask(sEffect);
            mScene.clearPlacement();
            walk(*actor);
            ASSERT_EQ(mScene.lights().size(), 1u);
            EXPECT_EQ(mScene.lights().front().mIntensity, shared.mIntensity);
            EXPECT_EQ(mScene.lights().front().mPosition, shared.mPosition);
            EXPECT_EQ(mScene.lights().front().mReach, shared.mReach);
            actor->setNodeMask(sActor);

            // Each creature its own lamp, and none outside a creature.
            osg::ref_ptr<osg::Group> other = new osg::Group;
            other->setNodeMask(sActor);
            const Plume third = makePlume(osg::Matrix::translate(500.0, 0.0, 0.0), true, map);
            emit(*third.mParticles, osg::Vec3f(), 3.0f, osg::Vec4f(1.0f, 0.2f, 0.0f, 1.0f));
            other->addChild(third.mRoot);
            osg::ref_ptr<osg::Group> both = new osg::Group;
            both->addChild(actor);
            both->addChild(other);
            mScene.clearPlacement();
            walk(*both);
            EXPECT_EQ(mScene.lights().size(), 2u);

            mScene.clearPlacement();
            other->setNodeMask(1u << 4);
            walk(*other);
            EXPECT_TRUE(mScene.lights().empty()) << "a flame on no actor lights as it always did";

            actor->addChild(makeLightSource(66.0f, osg::Vec4f(1, 1, 1, 1)));
            mScene.clearPlacement();
            walk(*actor);
            ASSERT_EQ(mScene.lights().size(), 1u) << "the creature's authored lamp replaces the generated fill";
            EXPECT_EQ(Shaders::lightFill(mScene.lights().front().mTraits), 0.0f);

            actor->removeChildren(0, actor->getNumChildren());
            const Plume smoke = makePlume(osg::Matrix::identity(), false, map);
            emit(*smoke.mParticles, osg::Vec3f(), 3.0f, osg::Vec4f(1, 1, 1, 1));
            actor->addChild(smoke.mRoot);
            mScene.clearPlacement();
            walk(*actor);
            EXPECT_TRUE(mScene.lights().empty()) << "ordinary creature particles do not emit light";

            // 300 actors with no flame against the world's room of 256 glows: each asks for none.
            ASSERT_LT(sWorldExtractorRoom.mEffects, 300u);
            osg::ref_ptr<osg::Group> town = new osg::Group;
            for (std::int32_t at = 0; at < 300; ++at)
            {
                osg::ref_ptr<osg::Group> bystander = new osg::Group;
                bystander->setNodeMask(sActor);
                town->addChild(bystander);
            }
            mScene.clearPlacement();
            walk(*town);
            EXPECT_EQ(mExtractor.countPastRoom(), PastRoom{});
        }

        /// A lamp the record says animates is mirrored at the instant the walk was told, not at rest.
        ///
        /// **Because nothing else here would do it.** The game animates its lights in the update traversal,
        /// which the harness does not run over the cell it stages; a light's animation is a function of the
        /// world's clock alone, which the walk holds, so the walk is where the two can agree.
        TEST_F(RtxSceneExtractorTest, aWalkMirrorsALampAtTheInstantItWasToldRatherThanAtRest)
        {
            Rtx::SceneIdentities identities;
            ESM::Light record;
            record.mData.mRadius = 100;
            record.mData.mColor = 0x00FFFFFF;
            record.mData.mFlags = ESM::Light::PulseSlow;

            osg::ref_ptr<SceneUtil::LightSource> lamp
                = SceneUtil::createLightSource(SceneUtil::LightCommon(record), sLightMask, /*isExterior=*/false);

            const auto litAt = [&lamp, &identities](double seconds) {
                Rtx::SceneDesc scene(identities);
                WalkContext context{};
                SceneExtractor extractor(scene, context, sSubjectExtractorRoom, HoldTier::Shown);
                extractor.stepClock(seconds, 0.0);
                extractor.extract(*lamp, osg::Matrixd::identity(), 0);

                const std::span<const Rtx::Light> lights = scene.lights();
                EXPECT_EQ(lights.size(), 1u);

                return lights.empty() ? 0.0f : lights[0].mIntensity.x();
            };

            float deepest = 0.0f;

            // A slow pulse turns once in two seconds. Eight samples across it put one within an
            // eighth of a turn of an end, so the deepest is at least `0.75 * 0.375` from the middle.
            for (std::int32_t i = 0; i < 8; ++i)
            {
                const float lit = litAt(static_cast<double>(i) * 0.25);

                // The game's band, a quarter to one of what the lamp radiates at full.
                EXPECT_GE(lit, sWhiteLampAtHundred * 0.25f);
                EXPECT_LE(lit, sWhiteLampAtHundred);

                deepest = std::max(deepest, std::abs(lit - sWhiteLampAtHundred * 0.625f));
            }

            EXPECT_GE(deepest, sWhiteLampAtHundred * 0.28f) << "the walk mirrored the lamp at rest";

            // And the instant is the whole of what decides it, so two walks over one clock agree.
            EXPECT_EQ(litAt(1.25), litAt(1.25));
        }
    }
}
