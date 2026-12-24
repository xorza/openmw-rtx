#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include <gtest/gtest.h>

#include <osg/BlendFunc>
#include <osg/CopyOp>
#include <osg/Geode>
#include <osg/Geometry>
#include <osg/Group>
#include <osg/Image>
#include <osg/Math>
#include <osg/Matrix>
#include <osg/Matrixd>
#include <osg/Node>
#include <osg/NodeVisitor>
#include <osg/StateAttribute>
#include <osg/StateSet>
#include <osg/Texture2D>
#include <osg/Vec3d>
#include <osg/Vec3f>
#include <osg/Vec4f>
#include <osg/observer_ptr>
#include <osg/ref_ptr>
#include <osgParticle/ConstantRateCounter>
#include <osgParticle/ModularEmitter>
#include <osgParticle/Particle>
#include <osgParticle/ParticleSystem>
#include <osgParticle/ParticleSystemUpdater>
#include <osgParticle/RadialShooter>
#include <osgParticle/range>

#include <apps/components_tests/rtx/support/allocations.hpp>
#include <apps/components_tests/rtx/support/graph.hpp>
#include <apps/components_tests/rtx/support/sceneholds.hpp>
#include <components/rtx/common/index.hpp>
#include <components/rtx/image/colour.hpp>
#include <components/rtx/mirror/extractionstats.hpp>
#include <components/rtx/mirror/sceneextractor.hpp>
#include <components/rtx/scene/mesh.hpp>
#include <components/rtx/scene/refusal.hpp>
#include <components/rtx/scene/refusals.hpp>
#include <components/rtx/scene/scenedesc.hpp>
#include <components/rtx/scene/sceneidentities.hpp>
#include <components/rtx/scene/sceneorigin.hpp>
#include <components/rtx/scene/sprite.hpp>
#include <components/rtx/scene/texturetable.hpp>
#include <components/rtx/shaders/scene.h>
#include <components/sceneutil/embeddedimage.hpp>
#include <components/sceneutil/material.hpp>
#include <components/sceneutil/statesetupdater.hpp>
#include <components/vfs/pathutil.hpp>

#include "fixture.hpp"

namespace Rtx::Testing
{
    namespace
    {
        /// A particle system is not geometry, and what comes out of it is a run of discs.
        ///
        /// Every number here is the file's own carried through one transform: the placement moves each sprite and
        /// its uniform scale widens it, because `NifOsg` asks for particle sizes in the emitter's own coordinates.
        TEST_F(RtxSceneExtractorTest, aParticleSystemPlacesSpritesAndNoMesh)
        {
            // Scaled by two and moved a hundred along x, so the radius and the position each prove a
            // different half of the transform.
            const Plume plume = makePlume(osg::Matrix::scale(2.0, 2.0, 2.0) * osg::Matrix::translate(100.0, 0.0, 0.0),
                /*additive=*/true);

            emit(*plume.mParticles, osg::Vec3f(0.0f, 0.0f, 5.0f), 3.0f, osg::Vec4f(1.0f, 0.5f, 0.25f, 0.5f));
            emit(*plume.mParticles, osg::Vec3f(0.0f, 0.0f, 9.0f), 1.0f, osg::Vec4f(1.0f, 1.0f, 1.0f, 1.0f));

            const ExtractionStats stats = walk(*plume.mRoot);

            EXPECT_EQ(stats.mEmitters, 1u);
            EXPECT_EQ(stats.mSprites, 2u);
            EXPECT_EQ(stats.mSkippedUnknown, 0u) << "a particle system is read, not passed over";
            EXPECT_EQ(stats.mInstances, 0u) << "sprites are the drawing, so there is nothing to build over";
            EXPECT_EQ(stats.mMeshesAdded, 0u);

            ASSERT_EQ(mScene.sprites().size(), 2u);

            // (0, 0, 5) scaled by two is (0, 0, 10), then moved to x = 100. The radius is the file's
            // three by the same two.
            const Rtx::Sprite& low = mScene.sprites()[0];
            EXPECT_EQ(low.mPosition, osg::Vec3f(100.0f, 0.0f, 10.0f));
            EXPECT_FLOAT_EQ(low.mRadius, 6.0f);
            // **The ramp's colour, decoded.** A particle's ramp is written in the space the artist
            // saw and a sprite is composited into light, so `(1, 0.5, 0.25)` reaches the table as
            // `(1, 0.2140411, 0.0508761)`. Within a millionth, because the curve is a `pow`.
            EXPECT_FLOAT_EQ(low.mColour.x(), 1.0f);
            EXPECT_NEAR(low.mColour.y(), 0.2140411f, 1e-6f);
            EXPECT_NEAR(low.mColour.z(), 0.0508761f, 1e-6f);

            // The colour ramp's alpha and the alpha ramp are separate and the rasterizer multiplies
            // them; here both are a half, so a quarter is what proves the product rather than one of
            // the two being read and the other dropped.
            EXPECT_FLOAT_EQ(low.mAlpha, 0.25f);

            EXPECT_EQ(mScene.sprites()[1].mPosition, osg::Vec3f(100.0f, 0.0f, 18.0f));
            EXPECT_FLOAT_EQ(mScene.sprites()[1].mRadius, 2.0f);

            // Two sprites four apart before the scale and eight after, each one wider than the
            // other: the box runs z = 4 to 20, so the centre is 12 and the reach 8.
            ASSERT_EQ(mScene.emitters().size(), 1u);
            EXPECT_EQ(mScene.emitters().front().mCentre, osg::Vec3f(100.0f, 0.0f, 12.0f));
            EXPECT_FLOAT_EQ(mScene.emitters().front().mReach, 8.0f);

            // The texture, and beside it the bake of its alpha the sprites are lit by.
            ASSERT_EQ(mScene.textures().getRows().size(), 2u);
            EXPECT_EQ(pathOf(mScene.textures().getRows()[TextureIndex(0)]), "textures/tx_fire_00.dds");
            EXPECT_TRUE(
                std::holds_alternative<SpriteLightTexture>(mScene.textures().getRows()[TextureIndex(1)].mSource));
            EXPECT_EQ(pathOf(mScene.textures().getRows()[TextureIndex(1)]), "textures/tx_fire_00.dds");
            EXPECT_EQ(mScene.emitters().front().mTexture, 0u);
            EXPECT_EQ(mScene.emitters().front().mLighting, 1u);

            // **Under an actor the game is fading the sprites fade with it**, as every fragment the
            // rasterizer draws is multiplied by `alpha * actorFade`: a torch's flame on an invisible
            // player. A half of each over the quarter above is a sixteenth.
            osg::ref_ptr<osg::Group> actor = new osg::Group;
            actor->getOrCreateStateSet()->addUniform(new osg::Uniform("actorFade", 0.5f));
            actor->getOrCreateStateSet()->addUniform(new osg::Uniform("alpha", 0.5f));
            actor->addChild(plume.mRoot);
            mScene.clearPlacement();
            walk(*actor, 0, 1);
            ASSERT_EQ(mScene.sprites().size(), 2u);
            EXPECT_FLOAT_EQ(mScene.sprites()[0].mAlpha, 0.0625f);

            // **And about the scene's origin, the sprites and their emitter's ball alike**: from the corner a tile
            // east of the world's own, each stands 8,192 less along x and as wide as it was.
            mScene.clearPlacement();
            mScene.setOrigin(SceneOrigin::nearest(Misc::WorldPosition(8192.0, 0.0, 0.0)));
            walk(*actor, 0, 2);
            ASSERT_EQ(mScene.sprites().size(), 2u);
            EXPECT_EQ(mScene.sprites()[0].mPosition, osg::Vec3f(-8092.0f, 0.0f, 10.0f));
            EXPECT_EQ(mScene.sprites()[1].mPosition, osg::Vec3f(-8092.0f, 0.0f, 18.0f));
            EXPECT_FLOAT_EQ(mScene.sprites()[0].mRadius, 6.0f);
            ASSERT_EQ(mScene.emitters().size(), 1u);
            EXPECT_EQ(mScene.emitters().front().mCentre, osg::Vec3f(-8092.0f, 0.0f, 12.0f));
            EXPECT_FLOAT_EQ(mScene.emitters().front().mReach, 8.0f);
        }

        /// A material that ignores the vertex is read for the colour and the alpha instead, and the particle's own
        /// are not.
        ///
        /// **The mist in every ancestral tomb.** `furn_mist256.nif` puts a `NiVertexColorProperty` that ignores the
        /// vertex at its root, and a half-opaque material under it, over particles whose colour says one: the
        /// rasterizer's `getDiffuseColor` reads the material, so each puff hides half of what its texture says.
        TEST_F(RtxSceneExtractorTest, aMaterialThatIgnoresTheVertexIsReadInsteadOfTheParticle)
        {
            const Plume plume = makePlume(osg::Matrix::identity(), /*additive=*/false);

            SceneUtil::Material& material = colours(*plume.mRoot->getStateSet());
            material.setVertexColorMode(SceneUtil::VertexColorModes::None);
            material.setDiffuse(osg::Vec4f(1.0f, 0.5f, 0.25f, 0.5f));

            // A particle that says the opposite of the material in every channel, at a quarter.
            emit(*plume.mParticles, osg::Vec3f(0.0f, 0.0f, 5.0f), 3.0f, osg::Vec4f(0.0f, 1.0f, 1.0f, 0.5f));

            walk(*plume.mRoot);
            ASSERT_EQ(mScene.sprites().size(), 1u);

            // The material's diffuse, decoded as the particle's ramp is decoded above, and its
            // opacity as it stands: nothing of the particle's quarter.
            const Rtx::Sprite& sprite = mScene.sprites()[0];
            EXPECT_FLOAT_EQ(sprite.mColour.x(), 1.0f);
            EXPECT_NEAR(sprite.mColour.y(), 0.2140411f, 1e-6f);
            EXPECT_NEAR(sprite.mColour.z(), 0.0508761f, 1e-6f);
            EXPECT_FLOAT_EQ(sprite.mAlpha, 0.5f);
        }

        /// A quad that hangs in the world hangs on the axis its own particle carries.
        ///
        /// **`osgParticle` turns both of a quad's axes by the angle the particle holds**, and
        /// `Weather::RainShooter` leans a raindrop into the wind that way, setting the angle off the wind speed as
        /// it fires each drop. An axis read from the system alone is the same for every drop.
        ///
        /// **And the placement turns that axis without scaling it**, because the sprite's radius already carries
        /// the scale: a quad reaches `mAxis * mRadius`, so scaling both would square it.
        TEST_F(RtxSceneExtractorTest, aQuadHangsOnTheAxisItsOwnParticleCarries)
        {
            // Turned a quarter turn about z and doubled, so the axis proves the turn and the radius
            // proves the scale.
            const Plume rain = makePlume(
                osg::Matrix::scale(2.0, 2.0, 2.0) * osg::Matrix::rotate(osg::PI_2, osg::Vec3d(0.0, 0.0, 1.0)),
                /*additive=*/false);

            // Morrowind's own rain shape: an across axis squashed to a tenth against an axis
            // pointing straight down.
            rain.mParticles->setParticleAlignment(osgParticle::ParticleSystem::FIXED);
            rain.mParticles->setAlignVectors(osg::Vec3f(0.1f, 0.0f, 0.0f), osg::Vec3f(0.0f, 0.0f, -1.0f));

            const osg::Vec4f white(1.0f, 1.0f, 1.0f, 1.0f);
            emit(*rain.mParticles, osg::Vec3f(), 3.0f, white);
            emit(*rain.mParticles, osg::Vec3f(), 3.0f, white)->setAngle(osg::Vec3f(osg::PIf / 6.0f, 0.0f, 0.0f));

            // A drop leant by an angle that is no number, as a wind speed the configuration left
            // undefined gives the shooter, and one the simulation put nowhere. Neither hangs
            // anywhere, and the emitter is measured over the two that do.
            constexpr float sNaN = std::numeric_limits<float>::quiet_NaN();
            emit(*rain.mParticles, osg::Vec3f(), 3.0f, white)->setAngle(osg::Vec3f(sNaN, 0.0f, 0.0f));
            emit(*rain.mParticles, osg::Vec3f(sNaN, 0.0f, 0.0f), 3.0f, white);

            walk(*rain.mRoot);

            ASSERT_EQ(mScene.emitters().size(), 1u);
            ASSERT_EQ(mScene.sprites().size(), 2u);
            EXPECT_EQ(mScene.emitters().front().mCentre, osg::Vec3f());
            EXPECT_TRUE(std::isfinite(mScene.emitters().front().mReach));
            EXPECT_EQ(mScene.refusals().count(Refused::Sprites), 1u)
                << "one refusal for the emitter, however many of its particles";

            // The width is the across axis's own length, and neither the turn nor the scale reaches
            // it — which is why it is the emitter's and is read once.
            EXPECT_FLOAT_EQ(mScene.emitters().front().mWidth, 0.1f);

            // A drop with no angle hangs where the content put it: a quarter turn about z leaves an
            // axis pointing down where it was, and the scale is the radius's alone.
            const Rtx::Sprite& straight = mScene.sprites()[0];
            EXPECT_NEAR(straight.mAxis.x(), 0.0f, 1e-6f);
            EXPECT_NEAR(straight.mAxis.y(), 0.0f, 1e-6f);
            EXPECT_NEAR(straight.mAxis.z(), -1.0f, 1e-6f);
            EXPECT_FLOAT_EQ(straight.mRadius, 6.0f) << "the radius is the one thing the scale reaches";

            // Thirty degrees about x takes (0, 0, -1) to (0, sin 30, -cos 30), and the quarter turn
            // about z takes that to (-sin 30, 0, -cos 30).
            const Rtx::Sprite& leaning = mScene.sprites()[1];
            EXPECT_NEAR(leaning.mAxis.x(), -0.5f, 1e-6f);
            EXPECT_NEAR(leaning.mAxis.y(), 0.0f, 1e-6f);
            EXPECT_NEAR(leaning.mAxis.z(), -0.8660254f, 1e-6f);

            // **A rotation cannot lengthen a streak**, so the drop that leans is the same drop.
            EXPECT_NEAR(leaning.mAxis.length(), 1.0f, 1e-6f);
            EXPECT_FLOAT_EQ(leaning.mRadius, straight.mRadius);
        }

        /// `SRC_ALPHA, ONE` is a flame and anything else covers, which decides whether the sprite is light or an
        /// albedo to be lit. The blend sits on the transform above the emitter, where `NifOsg` puts it, while the
        /// emitter's own state set says nothing about blending, so an answer read off the drawable is "covers".
        ///
        /// **And `ONE, ONE` is a flame whose texels add whole**, which the emitter says beside its being additive
        /// (as `MATERIAL_ADD_WHOLE` does for a surface): the sprite walk reads no alpha of its texture, so the
        /// sprites carry an alpha of one whatever their ramps say.
        TEST_F(RtxSceneExtractorTest, theBlendTellsAFlameFromSmoke)
        {
            Rtx::SceneIdentities identities;
            const auto extractOne
                = [&identities](osg::BlendFunc::BlendFuncMode source, osg::BlendFunc::BlendFuncMode destination) {
                      const Plume plume = makePlume(osg::Matrix::identity(), false);
                      plume.mRoot->getOrCreateStateSet()->setAttributeAndModes(
                          new osg::BlendFunc(source, destination), osg::StateAttribute::ON);
                      emit(*plume.mParticles, osg::Vec3f(), 1.0f, osg::Vec4f(1.0f, 1.0f, 1.0f, 0.25f));

                      Rtx::SceneDesc scene(identities);
                      WalkContext context{};
                      SceneExtractor extractor(scene, context, sSubjectExtractorRoom, HoldTier::Shown);
                      extractor.extract(*plume.mRoot, osg::Matrixd::identity(), 0);

                      EXPECT_EQ(scene.emitters().size(), 1u);
                      EXPECT_EQ(scene.sprites().size(), 1u);
                      return std::pair(scene.emitters().front().mFlags, scene.sprites().front().mAlpha);
                  };

            const auto [flame, flameAlpha] = extractOne(osg::BlendFunc::SRC_ALPHA, osg::BlendFunc::ONE);
            EXPECT_EQ(flame, Shaders::EMITTER_ADDITIVE);
            EXPECT_FLOAT_EQ(flameAlpha, 0.0625f) << "the colour's alpha and the alpha ramp, a quarter each";

            const auto [smoke, smokeAlpha] = extractOne(osg::BlendFunc::SRC_ALPHA, osg::BlendFunc::ONE_MINUS_SRC_ALPHA);
            EXPECT_EQ(smoke, 0u);
            EXPECT_FLOAT_EQ(smokeAlpha, 0.0625f);

            const auto [whole, wholeAlpha] = extractOne(osg::BlendFunc::ONE, osg::BlendFunc::ONE);
            EXPECT_EQ(whole, Shaders::EMITTER_ADDITIVE | Shaders::EMITTER_ADD_WHOLE);
            EXPECT_FLOAT_EQ(wholeAlpha, 1.0f);
        }

        /// A rain box with one quad of our own under it, which is all the walk can tell from a storm.
        ///
        /// **What `extractPrecipitation` is handed is a node and an eye**, so a group that drops
        /// nothing is enough to ask its question, and needs no content files to build.
        osg::ref_ptr<osg::Group> makeFalling()
        {
            osg::ref_ptr<osg::Geometry> drop = new osg::Geometry;
            drop->setVertexArray(
                Testing::makePositions({ { 0.0f, 0.0f, 0.0f }, { 1.0f, 0.0f, 0.0f }, { 0.0f, 1.0f, 0.0f } }));
            drop->addPrimitiveSet(Testing::makeTriangles({ 0, 1, 2 }));

            osg::ref_ptr<osg::Geode> holder = new osg::Geode;
            holder->addDrawable(drop);

            osg::ref_ptr<osg::Group> falling = new osg::Group;
            falling->addChild(holder);
            return falling;
        }

        /// A drop's own travel is its fall.
        ///
        /// **The box of drops carries no translation of its own**, so its particles are placed about the origin and
        /// the eye stands them in the world; anchoring the walk elsewhere would add the eye's step to every sprite's
        /// motion between two frames, a reprojection of the wrong thing.
        TEST(RtxSceneExtractorPrecipitationTest, dropsAreStoodAtTheEye)
        {
            SceneIdentities identities;
            const osg::ref_ptr<osg::Group> falling = makeFalling();
            const osg::Vec3f eye(1000.0f, -2000.0f, 300.0f);

            SceneDesc scene(identities);
            WalkContext context{};
            SceneExtractor extractor(scene, context, sSubjectExtractorRoom, HoldTier::Shown);
            extractor.extractPrecipitation(falling, Misc::WorldPosition(eye), 0);

            ASSERT_EQ(scene.placements().getCounts().mPlaced, 1u) << "the drop was not walked at all";
            EXPECT_EQ(placedAt(scene, PlacementIndex(0)), eye) << "the drops were stood somewhere other than the eye";

            // And a world with no weather over it, or a fall the game hides, is the other case the
            // one call answers.
            SceneDesc dry(identities);
            SceneExtractor none(dry, context, sSubjectExtractorRoom, HoldTier::Shown);
            none.extractPrecipitation(nullptr, Misc::WorldPosition(eye), 0);

            EXPECT_EQ(dry.placements().getCounts().mPlaced, 0u);
        }

        /// Whether a sprite falls from the sky is the walk's word and not the system's: the same
        /// plume is what a roof keeps off under `extractPrecipitation` and a hearth's smoke under
        /// `extract`, and a walk after a falling one is not left falling.
        TEST_F(RtxSceneExtractorTest, theWalkSaysWhetherAnEmittersSpritesFall)
        {
            Rtx::SceneIdentities identities;
            const Plume plume = makePlume(osg::Matrix::identity(), false);
            emit(*plume.mParticles, osg::Vec3f(), 1.0f, osg::Vec4f(1.0f, 1.0f, 1.0f, 1.0f));

            Rtx::SceneDesc scene(identities);
            SceneExtractor extractor(scene, mContext, sSubjectExtractorRoom, HoldTier::Shown);

            extractor.extractPrecipitation(plume.mRoot.get(), Misc::WorldPosition(), 0);
            ASSERT_EQ(scene.emitters().size(), 1u);
            EXPECT_TRUE(scene.emitters().front().falls());

            scene.clearPlacement();
            extractor.extract(*plume.mRoot, osg::Matrixd::identity(), 0);
            ASSERT_EQ(scene.emitters().size(), 1u);
            EXPECT_FALSE(scene.emitters().front().falls()) << "a walk after a falling one was left falling";
        }

        /// A dead slot keeps the position its last particle expired at, and an emitter with nothing alive places
        /// nothing at all, not a sphere with an empty run that every ray crossing it would reject a test later.
        ///
        /// **And a system with no texture draws untextured**, as the rasterizer draws it: the white texel, each
        /// particle in its own colour, lit as a flat card.
        TEST_F(RtxSceneExtractorTest, deadParticlesPlaceNothingAndAnUntexturedSystemDrawsWhite)
        {
            Rtx::SceneIdentities identities;
            const Plume spent = makePlume(osg::Matrix::identity(), true);
            osgParticle::Particle* particle
                = emit(*spent.mParticles, osg::Vec3f(0.0f, 0.0f, 5.0f), 3.0f, osg::Vec4f(1.0f, 1.0f, 1.0f, 1.0f));
            particle->kill();
            particle->update(0.0, false);
            ASSERT_FALSE(particle->isAlive());

            const ExtractionStats stats = walk(*spent.mRoot);

            EXPECT_EQ(stats.mEmitters, 0u);
            EXPECT_EQ(stats.mSprites, 0u);
            EXPECT_TRUE(mScene.emitters().empty());

            // The texture is registered the moment the emitter is met, alive or not: it is what the
            // array is built from, and one that turns up two hundred frames later has nowhere to go.
            // The bake of its alpha arrives with it, for the same reason.
            EXPECT_EQ(mScene.textures().getRows().size(), 2u);

            osg::ref_ptr<osg::Group> bare = new osg::Group;
            osg::ref_ptr<osgParticle::ParticleSystem> particles = new osgParticle::ParticleSystem;
            bare->addChild(particles);
            emit(*particles, osg::Vec3f(), 1.0f, osg::Vec4f(0.25f, 0.5f, 1.0f, 1.0f));

            Rtx::SceneDesc bareScene(identities);
            SceneExtractor bareExtractor(bareScene, mContext, sSubjectExtractorRoom, HoldTier::Shown);
            EXPECT_EQ(bareExtractor.extract(*bare, osg::Matrixd::identity(), 0).mEmitters, 1u);
            EXPECT_TRUE(bareScene.textures().getRows().empty()) << "a slot taken for no image";
            ASSERT_EQ(bareScene.emitters().size(), 1u);
            EXPECT_EQ(bareScene.emitters().front().mTexture, Shaders::TEXTURE_NEUTRAL);
            EXPECT_EQ(bareScene.emitters().front().mLighting, Shaders::NO_TEXTURE) << "a bake of no alpha";
            ASSERT_EQ(bareScene.sprites().size(), 1u);
            EXPECT_EQ(bareScene.sprites().front().mColour, Rtx::decodeColour(osg::Vec4f(0.25f, 0.5f, 1.0f, 1.0f)))
                << "the particle's own colour";

            // Neither is a refusal: a particle that died draws nothing in the game either, and a
            // system with no texture draws.
            EXPECT_EQ(mScene.refusals().count(Refused::Emitter), 0u);
            EXPECT_EQ(bareScene.refusals().count(Refused::Emitter), 0u);
        }

        /// **A model's own sprite is drawn under its stamp, and a nameless one refused**, as a
        /// surface's own image is (`SceneUtil::EmbeddedImage`): the texture and its bake are keyed by
        /// the model and the record.
        TEST_F(RtxSceneExtractorTest, aModelsOwnSpriteIsDrawnUnderItsStampAndANamelessOneRefused)
        {
            Rtx::SceneIdentities identities;
            const osg::ref_ptr<osg::Image> own = new osg::Image;
            SceneUtil::EmbeddedImage::stamp(*own, "meshes/e/magic_cast.nif", 3);
            const Plume stamped = makePlume(osg::Matrix::identity(), true, own);
            emit(*stamped.mParticles, osg::Vec3f(), 1.0f, osg::Vec4f(1.0f, 1.0f, 1.0f, 1.0f));
            walk(*stamped.mRoot);

            EXPECT_EQ(mScene.refusals().count(Refused::Emitter), 0u);
            ASSERT_EQ(mScene.textures().getRows().size(), 2u);
            EXPECT_EQ(pathOf(mScene.textures().getRows()[TextureIndex(0)]), "meshes/e/magic_cast.nif#3");
            EXPECT_TRUE(
                std::holds_alternative<SpriteLightTexture>(mScene.textures().getRows()[TextureIndex(1)].mSource));
            ASSERT_EQ(mScene.emitters().size(), 1u);
            EXPECT_EQ(mScene.emitters().front().mTexture, 0u);

            const osg::ref_ptr<osg::Image> nameless = new osg::Image;
            const Plume unnamed = makePlume(osg::Matrix::identity(), true, nameless);
            unnamed.mParticles->setName("nameless");
            emit(*unnamed.mParticles, osg::Vec3f(), 1.0f, osg::Vec4f(1.0f, 1.0f, 1.0f, 1.0f));
            Rtx::SceneDesc namelessScene(identities);
            SceneExtractor namelessExtractor(namelessScene, mContext, sSubjectExtractorRoom, HoldTier::Shown);
            namelessExtractor.extract(*unnamed.mRoot, osg::Matrixd::identity(), 0);

            EXPECT_EQ(namelessScene.refusals().count(Refused::Emitter), 1u);
            EXPECT_TRUE(namelessScene.textures().getRows().empty()) << "a slot taken for an image with no name";
        }

        /// An emitter's sprite is on no material, so the sweep has to speak for it itself.
        ///
        /// The emitter outlives a textured quad here, and the texture the quad wore is what proves
        /// the sweep is doing anything at all: a pass that kept every texture would keep both.
        TEST_F(RtxSceneExtractorTest, aSweepKeepsTheTextureAnEmitterIsStillDrawingWith)
        {
            osg::ref_ptr<osg::Geometry> stone = makeQuad();
            paint(*stone->getOrCreateStateSet(), "textures/tx_stone_01.dds");

            const Plume plume = makePlume(osg::Matrix::identity(), /*additive=*/true);
            emit(*plume.mParticles, osg::Vec3f(), 1.0f, osg::Vec4f(1.0f, 1.0f, 1.0f, 1.0f));

            osg::ref_ptr<osg::Group> both = new osg::Group;
            both->addChild(stone);
            both->addChild(plume.mRoot);

            walk(*both);
            ASSERT_EQ(mScene.textures().getRows().size(), 3u) << "the stone's, the sprite's and the sprite's bake";
            ASSERT_TRUE(mExtractor.retire().empty());

            mScene.clearPlacement();
            walk(*plume.mRoot);

            const Retirement went = mExtractor.retire();

            EXPECT_EQ(went.mMeshes, 1u) << "the stone the second walk did not meet";
            EXPECT_EQ(went.mMaterials, 1u);

            // No slot is reclaimed, so what this asserts is that the sprite's texture is still *named*, which is what
            // the emitter map exists for: a sprite hangs off no material. The stone's went with its material.
            ASSERT_EQ(mScene.textures().getRows().size(), 3u);
            EXPECT_TRUE(pathOf(mScene.textures().getRows()[TextureIndex(0)]).empty())
                << "the stone's texture outlived the stone";
            EXPECT_EQ(pathOf(mScene.textures().getRows()[TextureIndex(1)]), "textures/tx_fire_00.dds");
            EXPECT_TRUE(
                std::holds_alternative<SpriteLightTexture>(mScene.textures().getRows()[TextureIndex(2)].mSource))
                << "the sprite's bake went with the stone";

            // And the emitter still draws with it.
            mScene.clearPlacement();
            walk(*plume.mRoot);

            ASSERT_EQ(mScene.emitters().size(), 1u);
            EXPECT_EQ(mScene.emitters().front().mTexture, 1u) << "the sprite lost the slot it was given";
            EXPECT_EQ(mScene.emitters().front().mLighting, 2u) << "the bake lost the slot it was given";
            EXPECT_EQ(mScene.textures().getRows().size(), 3u) << "the sprite's path was added a second time";

            // **And the other way round, on the frame the sweep does not look at.** The stone comes back and then the
            // emitter goes, taking no mesh and no material with it, the frame `SceneDesc::release` answers with two
            // comparisons; the sprite's slot has to be given back by whatever was holding it.
            mScene.clearPlacement();
            walk(*both);
            ASSERT_TRUE(mExtractor.retire().empty());
            ASSERT_EQ(pathOf(mScene.textures().getRows()[TextureIndex(0)]), "textures/tx_stone_01.dds");

            mScene.clearPlacement();
            walk(*stone);

            EXPECT_TRUE(mExtractor.retire().empty()) << "an emitter is neither a mesh nor a material";
            EXPECT_TRUE(pathOf(mScene.textures().getRows()[TextureIndex(1)]).empty())
                << "the sprite outlived the emitter";
            EXPECT_TRUE(pathOf(mScene.textures().getRows()[TextureIndex(2)]).empty())
                << "the bake outlived the emitter";
        }

        /// **A sprite a full table refused draws once the table frees room, and is not asked again before.** The
        /// rule a material's texture keeps (`RefusedTakes`). No bake is taken for a sprite with no slot, because the
        /// bake is of the sprite's alpha; a bake refused where the sprite found room keeps the same rule.
        TEST_F(RtxSceneExtractorTest, aRefusedSpriteDrawsOnceTheTableFreesASlot)
        {
            TextureTable& textures = mScene.textures();
            Testing::SceneHolds holds(mScene);
            for (std::size_t at = 0; at < TextureTable::sCapacity; ++at)
                holds.texture(textures.add(VFS::Path::Normalized("textures/tx_" + std::to_string(at) + ".dds")));

            const Plume plume = makePlume(osg::Matrix::identity(), /*additive=*/true);
            emit(*plume.mParticles, osg::Vec3f(), 1.0f, osg::Vec4f(1.0f, 1.0f, 1.0f, 1.0f));

            for (std::uint32_t frame = 1; frame <= 2; ++frame)
            {
                mScene.clearPlacement();
                walk(*plume.mRoot, 0, frame);
                EXPECT_TRUE(mScene.emitters().empty()) << "a sprite with no slot drew on frame " << frame;
                EXPECT_EQ(textures.getRefused(), 1u) << "asked again on frame " << frame;
                EXPECT_EQ(textures.getRows().size(), TextureTable::sCapacity) << "a bake taken for no sprite";
            }

            // **One slot, which the sprite takes, and the bake is refused on its own terms**: the
            // sprite draws lit flat, and the bake is not asked again until the table frees more.
            holds.dropTexture(TextureIndex(9));
            for (std::uint32_t frame = 3; frame <= 4; ++frame)
            {
                mScene.clearPlacement();
                walk(*plume.mRoot, 0, frame);
                ASSERT_EQ(mScene.emitters().size(), 1u) << "the freed room was not asked for on frame " << frame;
                EXPECT_EQ(mScene.emitters().front().mTexture, 9u);
                EXPECT_EQ(mScene.emitters().front().mLighting, Shaders::NO_TEXTURE) << "on frame " << frame;
                EXPECT_EQ(textures.getRefused(), 2u) << "the bake asked again on frame " << frame;
            }

            // A second slot, which the bake takes on the walk after.
            holds.dropTexture(TextureIndex(10));
            mScene.clearPlacement();
            walk(*plume.mRoot, 0, 5);

            EXPECT_EQ(textures.getRefused(), 2u);
            ASSERT_EQ(mScene.emitters().size(), 1u);
            EXPECT_EQ(mScene.emitters().front().mTexture, 9u);
            EXPECT_EQ(mScene.emitters().front().mLighting, 10u) << "a refused bake was never asked for again";
        }

        /// What a system draws with is read off its chain once and kept: a texture swapped on a state set behind
        /// the walk's back is not seen, because nothing on the chain animates. Under a controller, the one thing
        /// that can change it, the swap is followed and the slots change hands.
        TEST_F(RtxSceneExtractorTest, anEmittersSpriteIsReadOnceUnlessItsChainAnimates)
        {
            const Plume plume = makePlume(osg::Matrix::identity(), /*additive=*/true);
            emit(*plume.mParticles, osg::Vec3f(), 1.0f, osg::Vec4f(1.0f, 1.0f, 1.0f, 1.0f));

            walk(*plume.mRoot);
            ASSERT_EQ(mScene.emitters().size(), 1u);
            const std::uint32_t first = mScene.emitters().front().mTexture;
            EXPECT_EQ(pathOf(mScene.textures().getRows()[TextureIndex(first)]), "textures/tx_fire_00.dds");

            // Unit nought rebound by hand, which no controller did.
            osg::ref_ptr<osg::Image> second = new osg::Image;
            second->setFileName("textures/tx_fire_01.dds");
            plume.mRoot->getStateSet()->setTextureAttribute(0, new osg::Texture2D(second), osg::StateAttribute::ON);

            mScene.clearPlacement();
            walk(*plume.mRoot);
            ASSERT_EQ(mScene.emitters().size(), 1u);
            EXPECT_EQ(mScene.emitters().front().mTexture, first) << "a chain nothing animates was read again";
            EXPECT_EQ(mScene.textures().getRows().size(), 2u);

            // **A state set swapped above the system is another chain**, read again though nothing
            // animates: it is keyed apart, and the sprite read off the old chain was kept for it.
            plume.mRoot->setStateSet(new osg::StateSet(*plume.mRoot->getStateSet(), osg::CopyOp::SHALLOW_COPY));
            mScene.clearPlacement();
            walk(*plume.mRoot);
            ASSERT_EQ(mScene.emitters().size(), 1u);
            const std::uint32_t reread = mScene.emitters().front().mTexture;
            EXPECT_EQ(pathOf(mScene.textures().getRows()[TextureIndex(reread)]), "textures/tx_fire_01.dds")
                << "a chain whose state set was swapped kept the sprite of the one it replaced";

            /// A controller on the root, which is what makes the chain one the walk reads again.
            class Rebind : public SceneUtil::StateSetUpdater
            {
            public:
                osg::ref_ptr<osg::Image> mSheet;
                osg::Texture::WrapMode mWrap = osg::Texture::REPEAT;

                void setDefaults(osg::StateSet* stateset) override { apply(stateset, nullptr); }

                void apply(osg::StateSet* stateset, osg::NodeVisitor*) override
                {
                    osg::ref_ptr<osg::Texture2D> texture = new osg::Texture2D(mSheet);
                    texture->setWrap(osg::Texture::WRAP_S, mWrap);
                    texture->setWrap(osg::Texture::WRAP_T, mWrap);
                    stateset->setTextureAttribute(0, texture, osg::StateAttribute::ON);
                }
            };

            osg::ref_ptr<Rebind> controller = new Rebind;
            controller->mSheet = second;
            plume.mRoot->addUpdateCallback(controller);

            mScene.clearPlacement();
            walk(*plume.mRoot);
            ASSERT_EQ(mScene.emitters().size(), 1u);
            const std::uint32_t swapped = mScene.emitters().front().mTexture;
            EXPECT_EQ(pathOf(mScene.textures().getRows()[TextureIndex(swapped)]), "textures/tx_fire_01.dds")
                << "an animated chain kept the sprite it no longer wears";

            // The old sheet and its bake went back with the first swap and the new pair took their
            // slots: nothing else named them, and the table is no longer than it was.
            EXPECT_EQ(mScene.textures().getRows().size(), 2u);
            for (const TextureRow& row : mScene.textures().getRows())
                EXPECT_NE(pathOf(row), "textures/tx_fire_00.dds") << "the sprite an emitter stopped wearing was kept";

            // **The same sheet under another wrap is another slot**: clamped by the controller where it repeated, it
            // is taken anew as a clamped reading, and the repeated one goes back.
            const auto wrapWorn
                = [&] { return mScene.textures().getRows()[TextureIndex(mScene.emitters().front().mTexture)].mWrap; };
            EXPECT_EQ(wrapWorn(), TextureWrap::Repeat);
            controller->mWrap = osg::Texture::CLAMP_TO_EDGE;
            mScene.clearPlacement();
            walk(*plume.mRoot);
            ASSERT_EQ(mScene.emitters().size(), 1u);
            EXPECT_EQ(wrapWorn(), TextureWrap::Clamp) << "a sprite kept the wrap its chain no longer states";
            EXPECT_EQ(mScene.textures().getRows().size(), 2u) << "the repeated reading was kept";

            // And a chain that animates to an image with no file is a system that draws nothing:
            // its slots go back once, on the frame it lost them, and the sweep after gives back
            // nothing twice.
            controller->mSheet = new osg::Image;
            mScene.clearPlacement();
            walk(*plume.mRoot);
            EXPECT_TRUE(mScene.emitters().empty()) << "a system with no sprite drew";
            for (const TextureIndex slot : everyRow<TextureIndex>(mScene.textures().getRows().size()))
                EXPECT_FALSE(mScene.textures().isLive(slot))
                    << "slot " << slot.at() << " the emitter stopped wearing was kept";

            mScene.clearPlacement();
            walk(*plume.mRoot);
            EXPECT_TRUE(mScene.emitters().empty());
        }

        /// **A chain whose key nothing but the keys' table holds keeps it while the walk meets it.** An emitter's
        /// and a refused mesh's chains are two stating links each, keyed by a pair nothing else holds; a painted
        /// quad's material goes on frame 2, which sweeps the keys. Swept by whether anything held them, the pairs
        /// would go and frame 3 would make a new state set for each: it must reach the heap not at all. A key the walk
        /// meets no more goes on the sweep that takes what held it, an emitter as a material.
        TEST_F(RtxSceneExtractorTest, aKeyTheWalkMeetsIsKeptWhenASweepTakesAMaterial)
        {
            const Plume plume = makePlume(osg::Matrix::identity(), /*additive=*/true);
            plume.mParticles->getOrCreateStateSet()->setMode(GL_CULL_FACE, osg::StateAttribute::OFF);
            emit(*plume.mParticles, osg::Vec3f(), 1.0f, osg::Vec4f(1.0f, 1.0f, 1.0f, 1.0f));

            osg::ref_ptr<osg::Group> refusedParent = new osg::Group;
            refusedParent->getOrCreateStateSet()->setMode(GL_CULL_FACE, osg::StateAttribute::OFF);
            osg::ref_ptr<osg::Geometry> refused = makeIndexPastItsVertices();
            refused->getOrCreateStateSet()->setMode(GL_BLEND, osg::StateAttribute::ON);
            refusedParent->addChild(refused);

            osg::ref_ptr<osg::Geometry> painted = makeQuad();
            paint(*painted->getOrCreateStateSet(), "textures/tx_painted.dds");

            osg::ref_ptr<osg::Group> root = new osg::Group;
            root->addChild(plume.mRoot);
            root->addChild(refusedParent);
            root->addChild(painted);

            for (std::size_t frame = 1; frame <= 3; ++frame)
            {
                if (frame == 2)
                    root->removeChild(painted);

                mScene.clearPlacement();
                const std::size_t spent = Testing::allocationsIn([&] { walk(*root, 0, frame); });
                const Retirement went = mExtractor.retire();
                mExtractor.getReleased().clear();

                if (frame == 2)
                {
                    EXPECT_EQ(went.mMaterials, 1u) << "the painted quad's material did not go";
                }
                if (frame == 3)
                {
                    EXPECT_EQ(spent, 0u) << spent << " allocations on the frame after the sweep";
                }
            }

            // **And an emitter's key goes with its emitter, on a sweep that frees no material**: the emitter held
            // its key, so swept before the emitters, or only where a material went, the pair stayed with both of its
            // state sets until some later sweep freed a material. Each is held by its node, by this test and, while
            // the pair stands, by the pair.
            const osg::ref_ptr<const osg::StateSet> above = plume.mRoot->getStateSet();
            const osg::ref_ptr<const osg::StateSet> own = plume.mParticles->getStateSet();
            EXPECT_EQ(above->referenceCount(), 3);
            EXPECT_EQ(own->referenceCount(), 3);
            root->removeChild(plume.mRoot);
            mScene.clearPlacement();
            walk(*root, 0, 4);
            EXPECT_EQ(mExtractor.retire().mMaterials, 0u);
            mExtractor.getReleased().clear();
            EXPECT_EQ(above->referenceCount(), 2) << "the pair outlived its emitter";
            EXPECT_EQ(own->referenceCount(), 2) << "the pair outlived its emitter";
        }

        /// **An emitter described again under another key lets the old one go at the sweep, which takes the pair
        /// made for it.** A state set swapped above a system with no controller is another chain
        /// (`anEmittersSpriteIsReadOnceUnlessItsChainAnimates`). Where the key is the one link that states, the
        /// emitter's hold is the last once its node let go: dropped where the walk stood, the state set ended on the
        /// frame's thread, as the image it drew with did. Where it is a pair, the keys' table holds it with both of
        /// its links: swept only for an emitter that went, the three stayed until some later sweep.
        TEST_F(RtxSceneExtractorTest, anEmitterDescribedUnderAnotherKeyLetsTheOldOneGoAtTheSweep)
        {
            const Plume plume = makePlume(osg::Matrix::identity(), /*additive=*/true);
            emit(*plume.mParticles, osg::Vec3f(), 1.0f, osg::Vec4f(1.0f, 1.0f, 1.0f, 1.0f));
            const auto walkFrame = [&](const std::size_t frame) {
                mScene.clearPlacement();
                walk(*plume.mRoot, 0, frame);
            };
            const auto swapRootsStateSet = [&] {
                plume.mRoot->setStateSet(new osg::StateSet(*plume.mRoot->getStateSet(), osg::CopyOp::SHALLOW_COPY));
            };

            walkFrame(1);
            EXPECT_EQ(mExtractor.retire().mMaterials, 0u);
            mExtractor.getReleased().clear();

            // The one link that states is its own key, held by its node and by the emitter.
            const osg::observer_ptr<osg::StateSet> alone = plume.mRoot->getStateSet();
            swapRootsStateSet();
            walkFrame(2);
            EXPECT_TRUE(alone.valid()) << "the key an emitter let go of ended where the walk stood";
            EXPECT_EQ(mExtractor.retire().mMaterials, 0u);
            EXPECT_TRUE(alone.valid()) << "what the sweep let go of is the sink's until its owner hands it on";
            mExtractor.getReleased().clear();
            EXPECT_FALSE(alone.valid()) << "the key an emitter let go of is held past the sink";

            // The image it drew with goes the same way: unit nought rebound by hand leaves the emitter the old image's
            // one holder, and the chain keyed anew is read again.
            const osg::observer_ptr<osg::Image> drawn = plume.mRoot->getStateSet()
                                                            ->getTextureAttribute(0, osg::StateAttribute::TEXTURE)
                                                            ->asTexture()
                                                            ->getImage(0);
            osg::ref_ptr<osg::Image> second = new osg::Image;
            second->setFileName("textures/tx_fire_01.dds");
            plume.mRoot->getStateSet()->setTextureAttribute(0, new osg::Texture2D(second), osg::StateAttribute::ON);
            swapRootsStateSet();
            walkFrame(3);
            EXPECT_TRUE(drawn.valid()) << "the image an emitter stopped drawing with ended where the walk stood";
            EXPECT_EQ(mExtractor.retire().mMaterials, 0u);
            mExtractor.getReleased().clear();
            EXPECT_FALSE(drawn.valid()) << "the image an emitter stopped drawing with is held past the sink";

            // Two links that state are keyed by a pair, each link held by its node, by this test and by the pair.
            plume.mParticles->getOrCreateStateSet()->setMode(GL_CULL_FACE, osg::StateAttribute::OFF);
            walkFrame(4);
            EXPECT_EQ(mExtractor.retire().mMaterials, 0u);
            mExtractor.getReleased().clear();
            const osg::ref_ptr<const osg::StateSet> above = plume.mRoot->getStateSet();
            const osg::ref_ptr<const osg::StateSet> own = plume.mParticles->getStateSet();
            EXPECT_EQ(above->referenceCount(), 3);
            EXPECT_EQ(own->referenceCount(), 3);

            swapRootsStateSet();
            walkFrame(5);
            EXPECT_EQ(mExtractor.retire().mMaterials, 0u) << "no material went: the sweep is the emitter's key's";
            mExtractor.getReleased().clear();
            EXPECT_EQ(above->referenceCount(), 1) << "the pair outlived the key its emitter let go of";
            EXPECT_EQ(own->referenceCount(), 3) << "its node, this test and the pair of the chain it stands under";
        }

        /// Gives a plume what makes it run: something emitting at a fixed rate, and the updater that integrates it.
        ///
        /// Both go in above the system they drive, where `NifOsg` puts them and `osgParticle` needs them. Frozen on
        /// cull to start with, as a system arrives from a file: `_last_frame` moves in `drawImplementation` alone.
        void drive(Plume& plume, double perSecond, bool updaterAbove = true)
        {
            plume.mParticles->setFreezeOnCull(true);

            osgParticle::Particle& seed = plume.mParticles->getDefaultParticleTemplate();
            seed.setLifeTime(10.0f);
            seed.setSizeRange(osgParticle::rangef(2.0f, 2.0f));
            seed.setAlphaRange(osgParticle::rangef(1.0f, 1.0f));
            seed.setColorRange(
                osgParticle::rangev4(osg::Vec4f(1.0f, 1.0f, 1.0f, 1.0f), osg::Vec4f(1.0f, 1.0f, 1.0f, 1.0f)));

            osg::ref_ptr<osgParticle::ConstantRateCounter> counter = new osgParticle::ConstantRateCounter;
            counter->setNumberOfParticlesPerSecondToCreate(perSecond);

            // Straight up at a fixed speed, so that where a particle has got to is a number this
            // test can compare rather than a random direction.
            osg::ref_ptr<osgParticle::RadialShooter> shooter = new osgParticle::RadialShooter;
            shooter->setThetaRange(0.0f, 0.0f);
            shooter->setPhiRange(0.0f, 0.0f);
            shooter->setInitialSpeedRange(100.0f, 100.0f);
            shooter->setInitialRotationalSpeedRange(osg::Vec3f(), osg::Vec3f());

            osg::ref_ptr<osgParticle::ModularEmitter> emitter = new osgParticle::ModularEmitter;
            emitter->setParticleSystem(plume.mParticles);
            emitter->setCounter(counter);
            emitter->setShooter(shooter);

            osg::ref_ptr<osgParticle::ParticleSystemUpdater> updater = new osgParticle::ParticleSystemUpdater;
            updater->addParticleSystem(plume.mParticles);

            plume.mRoot->insertChild(0, emitter);
            if (updaterAbove)
                plume.mRoot->insertChild(1, updater);
            else
                plume.mRoot->addChild(updater);
        }

        /// Every sprite the scene holds, by height.
        std::vector<float> spriteHeights(const Rtx::SceneDesc& scene)
        {
            std::vector<float> heights;
            for (const Rtx::Sprite& sprite : scene.sprites())
                heights.push_back(sprite.mPosition.z());

            std::sort(heights.begin(), heights.end());
            return heights;
        }

        /// Where an emitter's particles have got to does not depend on where its updater sits.
        ///
        /// **`osgParticle` splits emission from integration across two sibling nodes**, so a walk reading particles
        /// as it passes them reads a different frame's worth depending on which sibling comes first. `NifOsg`
        /// puts the updater above the system and every model obeys that, so the dependency is invisible until
        /// something hand-built does not; reading after the walk has settled removes the question.
        TEST_F(RtxSceneExtractorTest, spritesAreReadAfterTheWalkRatherThanAsItPassesThem)
        {
            Rtx::SceneIdentities identities;
            const auto run = [&identities](bool updaterAbove) {
                resetRandom();

                Plume plume = makePlume(osg::Matrix::identity(), /*additive=*/true);
                drive(plume, 100.0, updaterAbove);

                Rtx::SceneDesc scene(identities);
                WalkContext context{};
                SceneExtractor extractor(scene, context, sSubjectExtractorRoom, HoldTier::Shown);

                // The first turn only starts the clock; the second emits and integrates.
                for (std::int32_t turn = 0; turn < 2; ++turn)
                {
                    scene.clearPlacement();
                    extractor.stepClock(0.1 * (turn + 1), 0.1);
                    extractor.extract(*plume.mRoot, osg::Matrixd::identity(), 0);
                }

                return spriteHeights(scene);
            };

            const std::vector<float> above = run(true);
            const std::vector<float> below = run(false);

            ASSERT_EQ(above.size(), 10u);
            EXPECT_EQ(above, below) << "the graph's order decided what a sprite's position was";

            // **And they have actually moved**, so that the agreement above is two settled reads
            // rather than two stale ones. A particle shot straight up at a hundred units a second
            // is at least a whole tenth-second step off the placer's origin, which is ten.
            EXPECT_GE(above.front(), 10.0f);
        }

        /// **A long step of the world is the emitters' whole step**, as the rasterizer's cull hands `osgParticle`
        /// the world's step however a script scales it: a second's step emits a hundred particles shot up at a
        /// hundred units a second and moves each a hundred, where a fifth of a second emitted and moved twenty.
        TEST_F(RtxSceneExtractorTest, aLongStepOfTheWorldIsTheEmittersWholeStep)
        {
            Rtx::SceneIdentities identities;
            resetRandom();
            Plume plume = makePlume(osg::Matrix::identity(), /*additive=*/true);
            drive(plume, 100.0, true);

            Rtx::SceneDesc scene(identities);
            SceneExtractor extractor(scene, mContext, sSubjectExtractorRoom, HoldTier::Shown);
            for (const double seconds : { 0.1, 1.1 })
            {
                scene.clearPlacement();
                extractor.stepClock(seconds, 1.0);
                extractor.extract(*plume.mRoot, osg::Matrixd::identity(), 0);
            }

            const std::vector<float> heights = spriteHeights(scene);
            ASSERT_FALSE(heights.empty());
            EXPECT_EQ(heights.size(), 100u) << "a second's hundred particles";
            EXPECT_NEAR(heights.front(), 100.0f, 1e-4f) << "the emitters stepped less than the world";
        }

        /// An emitter runs, and it runs once per turn of the emitter clock however often it is walked.
        ///
        /// **`osgParticle` hangs its whole simulation off the cull traversal**, which a ray tracer has none of, so
        /// without the walk claiming that name at the two nodes that ask, every system stands still on its authored
        /// seed. That failure is silent, hence an assertion on a count that moves rather than one that exists.
        TEST_F(RtxSceneExtractorTest, anEmitterRunsOnTheEmitterClockAndOnlyOncePerTurnOfIt)
        {
            Plume plume = makePlume(osg::Matrix::identity(), /*additive=*/true);
            drive(plume, 100.0);

            // **The first turn only starts the clock.** `ParticleProcessor` keeps the last time it saw and has none
            // yet, so a renderer that walks a cell once and shows it has to warm its emitters first.
            runWorld(0.1);
            EXPECT_EQ(walk(*plume.mRoot).mSprites, 0u);

            EXPECT_FALSE(plume.mParticles->getFreezeOnCull())
                << "freeze-on-cull asks whether the draw has touched this, and nothing here draws";

            // A tenth of a second at a hundred a second is ten.
            runWorld(0.1);
            EXPECT_EQ(walk(*plume.mRoot).mSprites, 10u);

            // **The same ten, and not another ten.** Every walk that reaches an emitter says it is a cull
            // traversal, and the game reaches this one twice a frame (world and weather);
            // `ParticleProcessor`'s once-per-frame guard keeps that to one step, while a single clock writes it.
            EXPECT_EQ(walk(*plume.mRoot).mSprites, 10u);

            // Ten more on the next turn, so the guard is a guard and not a stop.
            runWorld(0.1);
            EXPECT_EQ(walk(*plume.mRoot).mSprites, 20u);
        }

        /// **A jump in the world's clock is no step of the emitters**: a clock set an hour on (a harness standing a
        /// world at a moment) emits a tenth of a second's ten particles and not an hour's 360,000. A step backward
        /// is none at all.
        TEST_F(RtxSceneExtractorTest, aJumpInTheWorldsClockIsNoStepOfTheEmitters)
        {
            Plume plume = makePlume(osg::Matrix::identity(), /*additive=*/true);
            drive(plume, 100.0);

            runWorld(0.1);
            walk(*plume.mRoot);

            mWorldSeconds += 3600.0;
            runWorld(0.1);
            EXPECT_EQ(walk(*plume.mRoot).mSprites, 10u);

            mExtractor.stepClock(mWorldSeconds + 0.1, -10.0);
            EXPECT_EQ(walk(*plume.mRoot).mSprites, 10u);
        }

        /// A warm-up is frames drawn: every walk steps the emitters it meets on the clock above,
        /// and a walk whose clock did not move steps nothing, so the walk that follows three
        /// stepped ones finds what they emitted and adds nothing of its own.
        TEST_F(RtxSceneExtractorTest, everyWalkStepsTheEmittersItMeetsOnce)
        {
            Plume plume = makePlume(osg::Matrix::identity(), /*additive=*/true);
            drive(plume, 100.0);

            // Two of the three turns emit — the first only starts the clock.
            std::uint32_t seen = 0;
            for (std::int32_t turn = 0; turn < 3; ++turn)
            {
                runWorld(0.1);
                seen = walk(*plume.mRoot).mSprites;
            }
            EXPECT_EQ(seen, 20u);

            EXPECT_EQ(walk(*plume.mRoot).mSprites, 20u) << "a walk on a clock that did not move emits nothing";
        }

        /// **A walk that threw leaves nothing for the next one to place.** The emitters a walk met are read when it
        /// ends, and a throw is an end with no reading: the next walk would place them as its own, at their old
        /// places, and read their effects out of a refilled list.
        TEST_F(RtxSceneExtractorTest, aWalkThatThrewLeavesNoEmitterForTheNext)
        {
            const Plume plume = makePlume(osg::Matrix::identity(), /*additive=*/true);
            emit(*plume.mParticles, osg::Vec3f(), 1.0f, osg::Vec4f(1.0f, 1.0f, 1.0f, 1.0f));

            osg::ref_ptr<osg::Group> thrown = new osg::Group;
            thrown->addChild(plume.mRoot);
            thrown->addChild(new Throwing);
            EXPECT_THROW(walk(*thrown), std::runtime_error);

            osg::ref_ptr<osg::Group> empty = new osg::Group;
            const ExtractionStats next = walk(*empty);
            EXPECT_EQ(next.mEmitters, 0u);
            EXPECT_EQ(next.mSprites, 0u) << "the thrown walk's plume, placed by the walk after it";
        }

        /// **Nor the class it was inside.** A walk that threw under an effect's root left the next
        /// walk standing inside the effect, so a plain quad walked next was placed as an effect.
        TEST_F(RtxSceneExtractorTest, aWalkThatThrewInsideAnEffectLeavesTheNextOutside)
        {
            constexpr osg::Node::NodeMask sEffect = 1u << 1;
            mExtractor.setClassMask(Rtx::InstanceClass::Effect, sEffect);

            osg::ref_ptr<osg::Group> effect = new osg::Group;
            effect->setNodeMask(sEffect);
            effect->addChild(new Throwing);
            EXPECT_THROW(walk(*effect), std::runtime_error);

            ASSERT_EQ(walk(*makeQuad()).mInstances, 1u);
            EXPECT_EQ(mScene.placements().getRows()[PlacementIndex(0)].mInstance.mClass, Rtx::InstanceClass::Static);
        }

        /// **An emitter's sprites are read from its entry as the map holds it after the walk**, not where the entry
        /// stood when the walk met the emitter: emitters met later grow the map, which moves every entry. Four times
        /// the 2048 the extractor reserves, because the table rounds its room up (three thousand stayed inside it).
        /// Each plume stands one particle at its own x, so a sprite read through a moved entry would stand elsewhere.
        TEST_F(RtxSceneExtractorTest, anEmitterMetBeforeItsMapGrewPlacesItsOwnSprite)
        {
            constexpr std::size_t count = 4 * 2048;
            osg::ref_ptr<osg::Group> root = new osg::Group;
            std::vector<Plume> plumes;
            plumes.reserve(count);
            for (std::size_t at = 0; at < count; ++at)
            {
                plumes.push_back(makePlume(osg::Matrix::translate(static_cast<double>(at), 0.0, 0.0), true));
                emit(*plumes.back().mParticles, osg::Vec3f(), 1.0f, osg::Vec4f(1.0f, 1.0f, 1.0f, 1.0f));
                root->addChild(plumes.back().mRoot);
            }

            const ExtractionStats stats = walk(*root);
            EXPECT_EQ(stats.mEmitters, count);
            EXPECT_EQ(stats.mSprites, count);

            ASSERT_EQ(mScene.sprites().size(), count);
            for (std::size_t at = 0; at < count; ++at)
                EXPECT_EQ(mScene.sprites()[at].mPosition, osg::Vec3f(static_cast<float>(at), 0.0f, 0.0f))
                    << "plume " << at;
        }
    }
}
