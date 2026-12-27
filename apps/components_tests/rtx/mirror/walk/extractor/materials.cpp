#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <gtest/gtest.h>

#include <osg/AlphaFunc>
#include <osg/BlendFunc>
#include <osg/FrameStamp>
#include <osg/GL>
#include <osg/Geometry>
#include <osg/Group>
#include <osg/Image>
#include <osg/Matrix>
#include <osg/MatrixTransform>
#include <osg/Matrixd>
#include <osg/Node>
#include <osg/NodeVisitor>
#include <osg/PrimitiveSet>
#include <osg/StateAttribute>
#include <osg/StateSet>
#include <osg/Texture2D>
#include <osg/Texture>
#include <osg/Uniform>
#include <osg/Vec3f>
#include <osg/Vec4f>
#include <osg/observer_ptr>
#include <osg/ref_ptr>
#include <osgUtil/UpdateVisitor>

#include <apps/components_tests/rtx/support/allocations.hpp>
#include <apps/components_tests/rtx/support/graph.hpp>
#include <apps/components_tests/rtx/support/graphlight.hpp>
#include <apps/components_tests/rtx/support/image.hpp>
#include <apps/components_tests/rtx/support/sceneholds.hpp>
#include <components/nifosg/controller.hpp>
#include <components/resource/resourcesystem.hpp>
#include <components/resource/scenemanager.hpp>
#include <components/rtx/common/holdtier.hpp>
#include <components/rtx/common/index.hpp>
#include <components/rtx/image/specularlayout.hpp>
#include <components/rtx/image/textureencoding.hpp>
#include <components/rtx/image/texturewrap.hpp>
#include <components/rtx/mirror/reading/extractionstats.hpp>
#include <components/rtx/mirror/reading/lightbuilder.hpp>
#include <components/rtx/mirror/reading/statereading.hpp>
#include <components/rtx/mirror/reading/surfacedescription.hpp>
#include <components/rtx/mirror/templates/preparedmodel.hpp>
#include <components/rtx/mirror/templates/templatewalk.hpp>
#include <components/rtx/mirror/walk/sceneextractor.hpp>
#include <components/rtx/preprocess/threadcontent.hpp>
#include <components/rtx/scene/instancerecord.hpp>
#include <components/rtx/scene/light.hpp>
#include <components/rtx/scene/material.hpp>
#include <components/rtx/scene/materialtable.hpp>
#include <components/rtx/scene/refusal.hpp>
#include <components/rtx/scene/refusals.hpp>
#include <components/rtx/scene/scenedesc.hpp>
#include <components/rtx/scene/sceneidentities.hpp>
#include <components/rtx/scene/surface.hpp>
#include <components/rtx/scene/texturetable.hpp>
#include <components/rtx/shaders/scene.h>
#include <components/sceneutil/controller.hpp>
#include <components/sceneutil/embeddedimage.hpp>
#include <components/sceneutil/material.hpp>
#include <components/sceneutil/statesetupdater.hpp>
#include <components/sceneutil/texmat.hpp>
#include <components/sceneutil/texturetype.hpp>
#include <components/sceneutil/util.hpp>
#include <components/vfs/manager.hpp>
#include <components/vfs/pathutil.hpp>

#include "fixture.hpp"

namespace Rtx::Testing
{
    namespace
    {
        /// Morrowind scrolls lava, waterfalls and banners by moving a texture matrix rather than geometry. The
        /// sampler takes `uv * xy + zw`, so the scale-about-the-middle is resolved on the way through: a surface
        /// scaled by two with no offset samples `uv * 2 - 0.5`, the middle of the texture staying put.
        TEST_F(RtxSceneExtractorTest, aScrollingSurfaceCarriesItsUvTransformResolvedForTheSampler)
        {
            osg::ref_ptr<osg::Geometry> quad = makeQuad();
            paint(*quad->getOrCreateStateSet(), "lava.dds");

            // The matrix `NifOsg::UVController` builds for a scale of two by four and an offset of a
            // quarter by minus a half.
            const osg::Vec3f origin(0.5f, 0.5f, 0.0f);
            osg::Matrixf transform = osg::Matrixf::translate(origin);
            transform.preMultScale(osg::Vec3f(2.0f, 4.0f, 1.0f));
            transform.preMultTranslate(-origin);
            transform.setTrans(transform.getTrans() + osg::Vec3f(0.25f, -0.5f, 0.0f));
            SceneUtil::setupTexMatForStateSet(*quad->getOrCreateStateSet(), 0, transform);

            osg::ref_ptr<osg::Group> root = new osg::Group;
            root->addChild(quad);

            walk(*root);

            ASSERT_EQ(mScene.materials().getRows().size(), 1u);

            // 0.5 * (1 - 2) + 0.25 = -0.25, and 0.5 * (1 - 4) - 0.5 = -2.
            EXPECT_EQ(mScene.materials().getRows()[MaterialIndex(0)].getTextureTransform(),
                osg::Vec4f(2.0f, 4.0f, -0.25f, -2.0f));
        }

        /// The identity, and not by accident: every surface that does not scroll shares one sampler
        /// path with the ones that do, so the transform has to be a no-op rather than a branch.
        TEST_F(RtxSceneExtractorTest, aSurfaceThatDoesNotScrollCarriesTheIdentityTransform)
        {
            osg::ref_ptr<osg::Geometry> quad = makeQuad();
            paint(*quad->getOrCreateStateSet(), "stone.dds");

            osg::ref_ptr<osg::Group> root = new osg::Group;
            root->addChild(quad);

            walk(*root);

            ASSERT_EQ(mScene.materials().getRows().size(), 1u);
            EXPECT_EQ(mScene.materials().getRows()[MaterialIndex(0)].getTextureTransform(),
                osg::Vec4f(1.0f, 1.0f, 0.0f, 0.0f));
        }

        /// The same controller as an update callback, which is how `NifOsg` hangs everything not marked
        /// auto-play. `StateSetUpdater::applyUpdate` alternates the node's state set between two copies, one per
        /// traversal parity, so a mirror keying a material on that address would add one and sweep one every frame.
        TEST_F(RtxSceneExtractorTest, aMaterialKeepsItsSlotWhileTheNodesOwnStateSetAlternates)
        {
            osg::ref_ptr<ColourController> controller = new ColourController;

            osg::ref_ptr<osg::Group> node = new osg::Group;
            node->addChild(makeQuad());
            node->addUpdateCallback(controller);

            osgUtil::UpdateVisitor update;

            for (std::uint32_t pass = 1; pass <= 4; ++pass)
            {
                update.setTraversalNumber(pass);
                node->accept(update);

                mScene.clearPlacement();
                const ExtractionStats found = walk(*node, 0, pass);
                const Retirement went = mExtractor.retire();

                // The first pass is where everything arrives; what is asserted is that no later one
                // is, and the parity has turned over twice by the last.
                if (pass == 1)
                    continue;

                EXPECT_EQ(found.mMaterialsAdded, 0u) << "pass " << pass;
                EXPECT_EQ(found.mMaterialsReused, 1u) << "pass " << pass;
                EXPECT_EQ(went.mMaterials, 0u) << "pass " << pass << ": swept is added again next frame";
            }

            EXPECT_EQ(mScene.materials().getRows().size(), 1u);
        }

        /// **A sweep that freed a material costs the alternating node nothing the frame after.** The node's two
        /// state-set copies were two keys beneath the mirror's own, and the sweep erased whichever the walk had not
        /// met, to be made again the next frame; here beside a plain quad the game then takes away.
        TEST_F(RtxSceneExtractorTest, aSweepThatFreedAMaterialCostsTheAlternatingNodeNothing)
        {
            osg::ref_ptr<ColourController> controller = new ColourController;
            osg::ref_ptr<osg::Group> root = new osg::Group;
            paint(*root->getOrCreateStateSet(), "above.dds");
            osg::ref_ptr<osg::Group> node = new osg::Group;
            node->addChild(makeQuad());
            node->addUpdateCallback(controller);
            root->addChild(node);
            osg::ref_ptr<osg::Geometry> plain = makeQuad();
            paint(*plain->getOrCreateStateSet(), "plain.dds");
            root->addChild(plain);

            osgUtil::UpdateVisitor update;
            const auto frame = [&](std::uint32_t pass) {
                update.setTraversalNumber(pass);
                node->accept(update);
                mScene.clearPlacement();
                const std::size_t spent = Testing::allocationsIn([&] { walk(*root, 0, pass); });
                return std::pair{ spent, mExtractor.retire() };
            };

            for (std::uint32_t pass = 1; pass <= 3; ++pass)
                frame(pass);
            root->removeChild(plain);
            const auto [gone, swept] = frame(4);
            ASSERT_EQ(swept.mMaterials, 1u) << "the plain quad's material went";
            const auto [spent, after] = frame(5);
            EXPECT_EQ(spent, 0u) << spent << " allocations to walk a node the walk already held";
            EXPECT_EQ(after.mMaterials, 0u);
        }

        TEST_F(RtxSceneExtractorTest, degenerateTrianglesAreDropped)
        {
            // One real triangle and two zero-area ones, which is how a triangle strip restarts.
            osg::ref_ptr<osg::Geometry> geometry = new osg::Geometry;
            geometry->setVertexArray(makePositions({
                osg::Vec3f(0.0f, 0.0f, 0.0f),
                osg::Vec3f(1.0f, 0.0f, 0.0f),
                osg::Vec3f(1.0f, 1.0f, 0.0f),
            }));
            geometry->addPrimitiveSet(makeTriangles({ 0, 1, 2, 0, 0, 1, 2, 2, 2 }));

            walk(*geometry);

            EXPECT_EQ(mScene.meshes().getTriangleCount(), 1u);
        }

        TEST_F(RtxSceneExtractorTest, geometryWithNoTrianglesIsSkippedRatherThanAdded)
        {
            osg::ref_ptr<osg::Geometry> geometry = new osg::Geometry;
            geometry->setVertexArray(makePositions({ osg::Vec3f(0.0f, 0.0f, 0.0f) }));

            const ExtractionStats stats = walk(*geometry);

            EXPECT_EQ(stats.mSkippedEmpty, 1u);
            EXPECT_EQ(stats.mInstances, 0u);
            EXPECT_TRUE(mScene.meshes().getRows().empty());

            EXPECT_EQ(mScene.refusals().count(Refused::Mesh), 0u) << "a point with no triangle draws nothing anywhere";

            // Filed as it was found, so the next walk neither reads it nor adds it.
            mScene.clearPlacement();
            const ExtractionStats again = walk(*geometry, 0, 1);
            EXPECT_EQ(again.mSkippedEmpty, 0u) << "an empty drawable read again";
            EXPECT_EQ(again.mInstances, 0u);
            EXPECT_TRUE(mScene.meshes().getRows().empty());
        }

        /// **Lines are refused and not filed as empty**: the rasterizer draws an `NiLines`, and a ray
        /// has no width of theirs to meet, so the log says so once for the drawable.
        TEST_F(RtxSceneExtractorTest, linesAreRefusedWhereTheRasterizerDrawsThem)
        {
            osg::ref_ptr<osg::Geometry> geometry = new osg::Geometry;
            geometry->setName("a rope");
            geometry->setVertexArray(makePositions({ osg::Vec3f(0.0f, 0.0f, 0.0f), osg::Vec3f(1.0f, 0.0f, 0.0f) }));
            geometry->addPrimitiveSet(new osg::DrawArrays(GL_LINES, 0, 2));

            const ExtractionStats stats = walk(*geometry);
            EXPECT_EQ(stats.mInstances, 0u);
            EXPECT_EQ(mScene.refusals().count(Refused::Mesh), 1u);

            mScene.clearPlacement();
            walk(*geometry, 0, 1);
            EXPECT_EQ(mScene.refusals().count(Refused::Mesh), 1u) << "said once";
        }

        /// **What a surface states and the trace does not read is a refusal of its state**, named by
        /// its diffuse texture and said once whatever stands on it; the surface is drawn.
        TEST_F(RtxSceneExtractorTest, aSurfacesUnreadStateIsRefusedOnceAndTheSurfaceDrawn)
        {
            const auto multiplied = [] {
                osg::ref_ptr<osg::Geometry> quad = makeQuad();
                osg::StateSet& state = *quad->getOrCreateStateSet();
                paint(state, "textures/tx_a_steel.dds");
                state.setAttributeAndModes(new osg::BlendFunc(GL_DST_COLOR, GL_ZERO));
                return quad;
            };

            const ExtractionStats first = walk(*multiplied());
            EXPECT_EQ(first.mInstances, 1u) << "the surface is drawn";
            EXPECT_EQ(mScene.refusals().count(Refused::Surface), 1u);

            mScene.clearPlacement();
            walk(*multiplied(), 0, 1);
            EXPECT_EQ(mScene.refusals().count(Refused::Surface), 1u) << "said once for the texture";
        }

        /// A drawable that describes nothing inherits what the state sets above it say.
        ///
        /// **Folded down the chain, which is how OpenGL resolves it.** A NIF property applies to every shape below
        /// until another replaces it, and a drawable carrying a state set for an unrelated reason (a uniform) does
        /// not lose the surface it inherits by having one.
        TEST_F(RtxSceneExtractorTest, aDrawableWithNoDescriptionInheritsTheNearestOneAbove)
        {
            osg::ref_ptr<osg::Group> parent = new osg::Group;
            paint(*parent->getOrCreateStateSet(), "textures/tx_stone_01.dds");

            osg::ref_ptr<osg::Geometry> quad = makeQuad();
            quad->getOrCreateStateSet()->addUniform(new osg::Uniform("useFalloff", false));
            parent->addChild(quad);

            walk(*parent);

            ASSERT_EQ(mScene.materials().getRows().size(), 1u);
            ASSERT_EQ(mScene.textures().getRows().size(), 1u);
            EXPECT_EQ(pathOf(mScene.textures().getRows()[TextureIndex(0)]), "textures/tx_stone_01.dds");
            EXPECT_EQ(mScene.materials().getRows()[MaterialIndex(0)].mDiffuse, TextureIndex(0));

            // Nothing on the chain turned culling off, so the surface shows one face: the scene
            // root culls, and only a record that says otherwise makes a surface two-sided.
            EXPECT_FALSE(mScene.materials().getRows()[MaterialIndex(0)].mTwoSided);
        }

        /// A blend is what marks a cutout in this data, and it has to survive into the material: Morrowind's
        /// foliage, grates and banners use `NiAlphaProperty` over binary-alpha textures, and hardly anything sets
        /// an alpha test.
        ///
        /// **The texture's alpha decides between a cut and a pane.** A mask stays a cut however soft its fringe; a
        /// texture that never reaches solid is no mask (the Imperial lantern's glass peaks at 119). A test of the
        /// content's own only takes texels away, as `objects.frag` discards and then blends the rest: a pane under
        /// one stays a pane, cut at the test where it drops more than the pane's own cut. A file nothing here reads
        /// is a cut.
        TEST_F(RtxSceneExtractorTest, aBlendIsACutWhereItsTextureIsAMaskAndAPaneWhereItNeverCloses)
        {
            Rtx::SceneIdentities identities;
            const auto imageOf = [](std::array<std::uint8_t, 4> alphas) {
                osg::ref_ptr<osg::Image> image = Testing::makeImage("textures/tx_window_pane.dds", 2, 2);
                for (std::size_t texel = 0; texel < alphas.size(); ++texel)
                    image->data()[texel * 4 + 3] = alphas[texel];
                return image;
            };

            const auto extractOne
                = [&identities](bool blend, osg::Image* image, std::optional<float> test = std::nullopt) {
                      osg::ref_ptr<osg::Geometry> quad = makeQuad();
                      osg::StateSet& state = *quad->getOrCreateStateSet();
                      if (image != nullptr)
                          paint(state, *image);
                      else
                          paint(state, "textures/tx_leaves.dds");
                      if (blend)
                          state.setAttributeAndModes(new osg::BlendFunc, osg::StateAttribute::ON);
                      if (test.has_value())
                          state.setAttributeAndModes(new osg::AlphaFunc(osg::AlphaFunc::GREATER, *test));

                      Rtx::SceneDesc scene(identities);
                      WalkContext context{};
                      SceneExtractor extractor(scene, context, sSubjectExtractorRoom, HoldTier::Shown);
                      extractor.extract(*quad, osg::Matrixd::identity(), 0);

                      EXPECT_EQ(scene.materials().getRows().size(), 1u);
                      return scene.materials().getRows().items().front();
                  };

            const Rtx::Material unread = extractOne(true, nullptr);
            EXPECT_EQ(unread.mAlphaMode, AlphaMode::Blend);
            EXPECT_TRUE(unread.isCutout());
            EXPECT_FALSE(unread.isTranslucent()) << "a file nothing reads keeps the cut";

            const Rtx::Material plain = extractOne(false, nullptr);
            EXPECT_EQ(plain.mAlphaMode, AlphaMode::Opaque);
            EXPECT_FALSE(plain.isCutout());

            // A cut at a half misstates `min(a, 255 − a)` of a texel's `a`: of the leaf's fringe of 240, 15 of the
            // 495 painted, 0.030; of the crystal, solid at one texel and 119, 140 and 100 at the rest, `119 + 115 +
            // 100 = 334` of 614, 0.544, past `sPaneCutMisstates`.
            osg::ref_ptr<osg::Image> leaves = imageOf({ 0, 255, 240, 0 });
            const Rtx::Material leaf = extractOne(true, leaves);
            EXPECT_EQ(leaf.mDiffuseAlpha, DiffuseAlpha::Mask);
            EXPECT_FALSE(leaf.isTranslucent()) << "a mask with a soft fringe is cut";
            EXPECT_TRUE(leaf.getTraversed().mCutout);
            EXPECT_EQ(leaf.getAlphaTest().mReference, Shaders::ALPHA_BLEND_CUTOFF);

            osg::ref_ptr<osg::Image> crystal = imageOf({ 255, 119, 140, 100 });
            const Rtx::Material translucent = extractOne(true, crystal);
            EXPECT_EQ(translucent.mDiffuseAlpha, DiffuseAlpha::Translucent);
            EXPECT_TRUE(translucent.isTranslucent()) << "solid somewhere, but a cut misstates most of it";
            EXPECT_FALSE(translucent.isMedium()) << "all there, so a pane and no cloud";
            EXPECT_FALSE(translucent.isSoftEdged());
            EXPECT_EQ(translucent.getAlphaTest().mReference, Shaders::ALPHA_PANE_CUTOFF);

            osg::ref_ptr<osg::Image> glass = imageOf({ 119, 102, 119, 0 });
            const Rtx::Material pane = extractOne(true, glass);
            EXPECT_EQ(pane.mDiffuseAlpha, DiffuseAlpha::NeverSolid);
            EXPECT_TRUE(pane.isTranslucent()) << "a texture that never closes is a pane";
            EXPECT_FALSE(pane.isMedium()) << "all there, so a pane and no cloud";
            EXPECT_EQ(pane.getAlphaTest().mReference, Shaders::ALPHA_PANE_CUTOFF);
            EXPECT_TRUE(pane.getTraversed().placedAt(1.0f).mTranslucent);
            EXPECT_FALSE(pane.getTraversed().placedAt(1.0f).mCutout);

            const Rtx::Material tested = extractOne(true, glass, 0.5f);
            EXPECT_TRUE(tested.isTranslucent()) << "a test takes texels away, and the rest are a pane";
            EXPECT_EQ(tested.getAlphaTest().mReference, 0.5f) << "cut at the test, which drops more";

            // A Dunmer Lanterns Replacer glow card: a blend under `GREATER` nought, which cut at its test was a
            // solid sheet of every texel over nought.
            const Rtx::Material card = extractOne(true, glass, 0.0f);
            EXPECT_TRUE(card.isTranslucent());
            EXPECT_EQ(card.getAlphaTest().mReference, Shaders::ALPHA_PANE_CUTOFF)
                << "the test drops less than the pane's own cut";

            // The ring's reader hands over the same facts with its reading.
            PreparedModel model;
            osg::ref_ptr<osg::Geometry> quad = makeQuad();
            paint(*quad->getOrCreateStateSet(), *glass);
            quad->getOrCreateStateSet()->setAttributeAndModes(new osg::BlendFunc, osg::StateAttribute::ON);
            ThreadContent content;
            TemplateWalk walk(nullptr);
            walk.read(*quad, ~0u, model, content);
            ASSERT_EQ(model.mParts.size(), 1u);
            ASSERT_TRUE(model.mParts[0].mMaterial.mDiffuseFacts.has_value());
            EXPECT_FALSE(model.mParts[0].mMaterial.mDiffuseFacts->mReachesSolid);
        }

        /// **A pane's dark map tells traversal nothing, whatever its alpha**: a see-through hit's coverage is the
        /// diffuse's alpha alone (`candidateStops`), so a dark map with a texel under solid wears the same
        /// traversal as an opaque one, and neither is the maps' code (`Traversed::mMapped`).
        TEST_F(RtxSceneExtractorTest, aPanesDarkMapTellsTraversalNothingWhateverItsAlpha)
        {
            Rtx::SceneIdentities identities;
            const auto imageOf = [](std::string_view file, std::array<std::uint8_t, 4> alphas) {
                osg::ref_ptr<osg::Image> image = Testing::makeImage(file, 2, 2);
                for (std::size_t texel = 0; texel < alphas.size(); ++texel)
                    image->data()[texel * 4 + 3] = alphas[texel];
                return image;
            };
            osg::ref_ptr<osg::Image> glass = imageOf("textures/tx_glass.dds", { 119, 102, 119, 0 });

            const auto quadWearing = [&](osg::Image& dark, bool blend) {
                osg::ref_ptr<osg::Geometry> quad = makeQuad();
                osg::StateSet& state = *quad->getOrCreateStateSet();
                paint(state, *glass);
                paint(state, dark, TextureRole::Dark);
                if (blend)
                    state.setAttributeAndModes(new osg::BlendFunc, osg::StateAttribute::ON);
                return quad;
            };
            const auto extractOne = [&](osg::Image& dark, bool blend) {
                Rtx::SceneDesc scene(identities);
                WalkContext context{};
                SceneExtractor extractor(scene, context, sSubjectExtractorRoom, HoldTier::Shown);
                extractor.extract(*quadWearing(dark, blend), osg::Matrixd::identity(), 0);
                EXPECT_EQ(scene.materials().getRows().size(), 1u);
                return scene.materials().getRows().items().front();
            };

            osg::ref_ptr<osg::Image> opaque = imageOf("textures/tx_dark_opaque.dds", { 255, 255, 255, 255 });
            osg::ref_ptr<osg::Image> stained = imageOf("textures/tx_dark_stained.dds", { 255, 255, 255, 128 });

            const Rtx::Material clear = extractOne(*opaque, true);
            const Rtx::Material tinted = extractOne(*stained, true);
            EXPECT_TRUE(clear.isTranslucent());
            EXPECT_NE(clear.mDark, sNoRow);
            EXPECT_NE(tinted.mDark, sNoRow);
            EXPECT_EQ(tinted.getTraversed(), clear.getTraversed());
            EXPECT_FALSE(tinted.getTraversed().mMapped) << "a dark map is no map's code";
        }

        /// A surface that adds — `SRC_ALPHA, ONE` — is no cutout, no pane and no medium: it is
        /// placed under `MASK_ADDITIVE` alone, built non-opaque so the one query that gathers it
        /// walks every crossing, and met by nothing that shades. A `SRC_ALPHA, DST_ALPHA` reads
        /// the same, because the frame's alpha is one; `ONE, ONE` adds whole.
        TEST_F(RtxSceneExtractorTest, anAdditiveSurfaceIsPlacedOnItsOwnMaskAndMetByNothingThatShades)
        {
            Rtx::SceneIdentities identities;
            const auto extractOne = [&identities](GLenum source, GLenum destination, float opacity) {
                osg::ref_ptr<osg::Geometry> quad = makeQuad();
                osg::StateSet& state = *quad->getOrCreateStateSet();
                paint(state, "textures/vfx_alt_glow02.dds");
                state.setAttributeAndModes(new osg::BlendFunc(source, destination), osg::StateAttribute::ON);

                osg::ref_ptr<SceneUtil::Material> colours = new SceneUtil::Material;
                colours->setDiffuse(osg::Vec4f(1.0f, 1.0f, 1.0f, opacity));
                state.setAttribute(colours);

                Rtx::SceneDesc scene(identities);
                WalkContext context{};
                SceneExtractor extractor(scene, context, sSubjectExtractorRoom, HoldTier::Shown);
                extractor.extract(*quad, osg::Matrixd::identity(), 0);

                EXPECT_EQ(scene.materials().getRows().size(), 1u);
                const Rtx::Material material = scene.materials().getRows().items().front();

                RowVector<InstanceRecord, PlacementIndex> records;
                makeInstanceRecords(scene, records);
                EXPECT_EQ(records.size(), 1u);

                return std::pair(material, records.items().front());
            };

            const auto [adds, addsRecord] = extractOne(GL_SRC_ALPHA, GL_ONE, 0.5f);
            EXPECT_EQ(adds.mBlend, BlendKind::Add);
            EXPECT_TRUE(adds.isAdditive());
            EXPECT_FALSE(adds.isCutout());
            EXPECT_FALSE(adds.isTranslucent()) << "an alpha of a half on an additive surface covers nothing";
            EXPECT_FALSE(adds.isMedium());
            EXPECT_EQ(addsRecord.mMask, Shaders::MASK_ADDITIVE);
            EXPECT_TRUE(addsRecord.mAdditive);
            EXPECT_FALSE(addsRecord.mCutout);
            EXPECT_FALSE(addsRecord.mTranslucent);

            const auto [frameAlpha, frameRecord] = extractOne(GL_SRC_ALPHA, GL_DST_ALPHA, 1.0f);
            EXPECT_EQ(frameAlpha.mBlend, BlendKind::Add);
            EXPECT_EQ(frameRecord.mMask, Shaders::MASK_ADDITIVE);

            const auto [whole, wholeRecord] = extractOne(GL_ONE, GL_ONE, 1.0f);
            EXPECT_EQ(whole.mBlend, BlendKind::AddWhole);
            EXPECT_EQ(wholeRecord.mMask, Shaders::MASK_ADDITIVE);

            // And the pane it is not: the same alpha over `ONE_MINUS_SRC_ALPHA` is glass.
            const auto [over, overRecord] = extractOne(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, 0.5f);
            EXPECT_EQ(over.mBlend, BlendKind::Over);
            EXPECT_FALSE(over.isAdditive());
            EXPECT_TRUE(over.isTranslucent());
            EXPECT_EQ(overRecord.mMask, Shaders::MASK_STATIC);
            EXPECT_TRUE(overRecord.mTranslucent);
        }

        /// The white ambient the game gives a magic effect joins the material's glow, times the material's own
        /// ambient colour (`objects.frag`'s `ambientColor * ambientLight`): (0.5, 1, 0.25) under a white override
        /// adds its decode, with no override nothing. `decodeColour` gives 0.2140411, 1 and 0.0508761; an emission
        /// of 0.25 with a multiplier of two is 0.1017522. **The row carries the decoded ambient either way**
        /// (`Material::mAmbientColour`).
        TEST_F(RtxSceneExtractorTest, theAmbientTheGameOverridesJoinsTheGlowByTheMaterialsAmbient)
        {
            Rtx::SceneIdentities identities;
            const auto extractOne = [&identities](bool overridden) {
                osg::ref_ptr<osg::Geometry> quad = makeQuad();
                osg::StateSet& state = *quad->getOrCreateStateSet();

                osg::ref_ptr<SceneUtil::Material> colours = new SceneUtil::Material;
                colours->setAmbient(osg::Vec4f(0.5f, 1.0f, 0.25f, 1.0f));
                colours->setEmission(osg::Vec4f(0.25f, 0.25f, 0.25f, 1.0f));
                colours->setEmissiveMultiplier(2.0f);
                state.setAttribute(colours);
                if (overridden)
                    state.addUniform(new osg::Uniform("sun.ambient", osg::Vec4f(1.0f, 1.0f, 1.0f, 1.0f)));

                Rtx::SceneDesc scene(identities);
                WalkContext context{};
                SceneExtractor extractor(scene, context, sSubjectExtractorRoom, HoldTier::Shown);
                extractor.extract(*quad, osg::Matrixd::identity(), 0);
                EXPECT_EQ(scene.materials().getRows().size(), 1u);
                return scene.materials().getRows().items().front();
            };

            for (const bool overridden : { true, false })
            {
                const std::optional<osg::Vec3f> ambient = extractOne(overridden).mAmbientColour;
                ASSERT_TRUE(ambient.has_value()) << "the content stated one";
                EXPECT_NEAR(ambient->x(), 0.2140411f, 1.0e-6f);
                EXPECT_FLOAT_EQ(ambient->y(), 1.0f);
                EXPECT_NEAR(ambient->z(), 0.0508761f, 1.0e-6f);
            }

            const osg::Vec3f lit = extractOne(true).mEmissiveColour;
            EXPECT_NEAR(lit.x(), 0.1017522f + 0.2140411f, 1.0e-6f);
            EXPECT_NEAR(lit.y(), 0.1017522f + 1.0f, 1.0e-6f);
            EXPECT_NEAR(lit.z(), 0.1017522f + 0.0508761f, 1.0e-6f);

            const osg::Vec3f unlit = extractOne(false).mEmissiveColour;
            EXPECT_NEAR(unlit.x(), 0.1017522f, 1.0e-6f);
            EXPECT_NEAR(unlit.y(), 0.1017522f, 1.0e-6f);
            EXPECT_NEAR(unlit.z(), 0.1017522f, 1.0e-6f);
        }

        /// The environment map, its tint and the dark map with its unit all reach the material,
        /// each in its own slot, and a file bound clamped and bound repeating is two slots.
        TEST_F(RtxSceneExtractorTest, theEnvironmentAndDarkMapsReachTheMaterialAndAWrapIsASlotOfItsOwn)
        {
            osg::ref_ptr<osg::Geometry> quad = makeQuad();
            osg::StateSet& state = *quad->getOrCreateStateSet();
            paint(state, "textures/a_glass.dds");
            paint(state, "textures/tx_6th_dark.dds", TextureRole::Dark);
            paint(state, "textures/vfx_alt_envir.dds", TextureRole::Environment);
            state.addUniform(new osg::Uniform("envMapColor", osg::Vec4f(1.0f, 0.5f, 0.0f, 1.0f)));

            // The dark map at unit one, and the same file as the diffuse bound again clamped at
            // unit three — the loader binds one unit per texture and a wrap per texture.
            osg::ref_ptr<osg::Image> sameFile = new osg::Image;
            sameFile->setFileName("textures/a_glass.dds");
            osg::ref_ptr<osg::Texture2D> clamped = new osg::Texture2D(sameFile);
            clamped->setWrap(osg::Texture::WRAP_S, osg::Texture::CLAMP_TO_EDGE);
            clamped->setWrap(osg::Texture::WRAP_T, osg::Texture::CLAMP_TO_EDGE);
            state.setTextureAttributeAndModes(3, clamped, osg::StateAttribute::ON);
            state.setTextureAttribute(3, new SceneUtil::TextureType("emissiveMap"), osg::StateAttribute::ON);

            SurfaceDescription described;
            describeStateSet(state, described);
            EXPECT_EQ(described.getTextureUse(SurfaceMap::Emissive).mWrap, TextureWrap::Clamp);
            EXPECT_EQ(described.getTexture(SurfaceMap::Emissive), sameFile.get());
            EXPECT_EQ(described.getUnit(SurfaceMap::Emissive), 3);

            walk(*quad);

            ASSERT_EQ(mScene.materials().getRows().size(), 1u);
            const Rtx::Material& material = mScene.materials().getRows().items().front();
            EXPECT_NE(material.mDark, sNoRow);
            EXPECT_EQ(material.mDarkUnit, 1);
            EXPECT_EQ(material.mEmissiveUnit, 3);
            EXPECT_NE(material.mEnvironment, sNoRow);
            EXPECT_NEAR(material.mEnvironmentColour.x(), 1.0f, 1.0e-6f);
            EXPECT_NEAR(material.mEnvironmentColour.y(), 0.2140411f, 1.0e-6f);
            EXPECT_NEAR(material.mEnvironmentColour.z(), 0.0f, 1.0e-6f);

            EXPECT_NE(material.mDiffuse, material.mEmissive) << "one file under two wraps is two slots";
            EXPECT_EQ(pathOf(mScene.textures().getRows()[material.mDiffuse]),
                pathOf(mScene.textures().getRows()[material.mEmissive]));
            EXPECT_EQ(mScene.textures().getRows()[material.mDiffuse].mWrap, TextureWrap::Repeat);
            EXPECT_EQ(mScene.textures().getRows()[material.mEmissive].mWrap, TextureWrap::Clamp);
            EXPECT_EQ(mScene.textures().getRows().size(), 4u);
        }

        /// **A mod's detail, decal, bump and gloss maps reach the material at their units, and nothing is refused**:
        /// the bump and the gloss maps with the bump map's matrix and luma only beside an environment map, the one
        /// thing they change, and each makes the material a mapped one, which the trace compiles their code for.
        TEST_F(RtxSceneExtractorTest, aModsDetailDecalBumpAndGlossMapsReachTheMaterial)
        {
            const auto layered = [](bool environment) {
                osg::ref_ptr<osg::Geometry> quad = makeQuad();
                osg::StateSet& state = *quad->getOrCreateStateSet();
                paint(state, "textures/tx_hlaalu_wall2_01.dds");
                paint(state, "textures/tx_detail.dds", TextureRole::Detail);
                paint(state, "textures/tx_decal.dds", TextureRole::Decal);
                paint(state, "textures/tx_bump.dds", TextureRole::Bump);
                paint(state, "textures/tx_gloss.dds", TextureRole::Gloss);
                if (environment)
                    paint(state, "textures/vfx_alt_envir.dds", TextureRole::Environment);
                state.addUniform(new osg::Uniform("bumpMapMatrix", osg::Matrix2(0.5f, 0.0f, 0.0f, 0.5f)));
                state.addUniform(new osg::Uniform("envMapLumaBias", osg::Vec2f(1.0f, 0.0f)));
                return quad;
            };

            osg::ref_ptr<osg::Group> root = new osg::Group;
            root->addChild(layered(false));
            root->addChild(layered(true));
            walk(*root);
            const auto rows = mScene.materials().getRows();
            ASSERT_EQ(rows.size(), 2u);
            const bool bareFirst = rows[MaterialIndex(0)].mEnvironment == sNoRow;
            const Rtx::Material& bare = rows[Rtx::MaterialIndex(bareFirst ? 0 : 1)];
            const Rtx::Material& shiny = rows[Rtx::MaterialIndex(bareFirst ? 1 : 0)];

            EXPECT_NE(bare.mDetail, sNoRow);
            EXPECT_EQ(bare.mDetailUnit, 1);
            EXPECT_NE(bare.mDecal, sNoRow);
            EXPECT_EQ(bare.mDecalUnit, 2);
            EXPECT_EQ(bare.mBump, sNoRow) << "a bump map with no environment map to move";
            EXPECT_EQ(bare.mGloss, sNoRow) << "a gloss map with no environment map to scale";
            EXPECT_EQ(bare.mBumpMatrix, osg::Vec4f()) << "kept with the bump map alone";
            EXPECT_TRUE(bare.getTraversed().mModMapped);
            EXPECT_FALSE(bare.getTraversed().mMapped) << "a mod's maps are not the normal and specular maps' code";
            EXPECT_EQ(mScene.refusals().count(Refused::Surface), 0u);

            EXPECT_NE(shiny.mEnvironment, sNoRow);
            EXPECT_NE(shiny.mBump, sNoRow);
            EXPECT_EQ(shiny.mBumpUnit, 3);
            EXPECT_NE(shiny.mGloss, sNoRow);
            EXPECT_EQ(shiny.mGlossUnit, 4);
            EXPECT_EQ(shiny.mBumpMatrix, osg::Vec4f(0.5f, 0.0f, 0.0f, 0.5f));
            EXPECT_EQ(shiny.mBumpLuma, osg::Vec2f(1.0f, 0.0f));
            EXPECT_EQ(mScene.refusals().count(Refused::Surface), 0u);

            // Each read as its encoding says: the bump map as data, the decal a colour as the diffuse is.
            EXPECT_EQ(mScene.textures().getRows()[shiny.mBump].mEncoding, TextureEncoding::Data);
            EXPECT_EQ(mScene.textures().getRows()[shiny.mDecal].mEncoding, TextureEncoding::Colour);
            EXPECT_EQ(mScene.textures().getRows()[shiny.mDetail].mEncoding, TextureEncoding::Colour);
            EXPECT_EQ(mScene.textures().getRows()[shiny.mGloss].mEncoding, TextureEncoding::Colour);
        }

        /// **A model's own image is traced under its stamp, and an image with no name is refused.** The NIF loader
        /// stamps an embedded image with the model and record (`SceneUtil::EmbeddedImage`), so two images of one
        /// record share a slot. One with neither a file nor a stamp is traced untextured, and the log says so once.
        TEST_F(RtxSceneExtractorTest, aModelsOwnImageIsTracedUnderItsStampAndANamelessOneRefused)
        {
            osg::ref_ptr<osg::Group> root = new osg::Group;
            std::array<osg::ref_ptr<osg::Image>, 3> images;
            for (osg::ref_ptr<osg::Image>& image : images)
            {
                image = new osg::Image;
                osg::ref_ptr<osg::Geometry> quad = makeQuad();
                paint(*quad->getOrCreateStateSet(), *image);
                root->addChild(quad);
            }
            SceneUtil::EmbeddedImage::stamp(*images[0], "meshes/i/tx_crystal_02.nif", 7);
            SceneUtil::EmbeddedImage::stamp(*images[1], "meshes/i/tx_crystal_02.nif", 7);

            walk(*root);

            std::vector<TextureIndex> diffuse;
            for (const Rtx::Material& material : mScene.materials().getRows())
                diffuse.push_back(material.mDiffuse);
            std::sort(diffuse.begin(), diffuse.end());
            ASSERT_EQ(diffuse.size(), 3u);
            EXPECT_NE(diffuse[0], sNoRow);
            EXPECT_EQ(diffuse[0], diffuse[1]) << "two images of one record took two slots";
            EXPECT_EQ(diffuse[2], sNoRow) << "the nameless image took a slot";
            EXPECT_EQ(pathOf(mScene.textures().getRows()[diffuse[0]]), "meshes/i/tx_crystal_02.nif#7");
            EXPECT_EQ(mScene.refusals().count(Refused::Texture), 1u);
        }

        /// **The companion maps reach the material, the specular map as its channels show it.** A normal map with
        /// height and one without are one map. A `_spec` of grey texels is classic, bound with its diffuse as the
        /// converted pair, each slot named for both files; channels that differ, `(0, 200, 255)`, are
        /// metal-roughness, read as data beside an authored base colour; with no specular map the diffuse is painted.
        /// **A normal map bound with its height is parallax**, not on a cutout, whose hole the traversal finds with
        /// no eye to shift by; its relief spans the lowest and highest alpha its texels hold, here 30 and 200.
        TEST_F(RtxSceneExtractorTest, theCompanionMapsReachTheMaterialAsDataAndTheSpecularMapOnlyInItsLayout)
        {
            // The rows as they stood, and their paths apart: a row names its path in its table's characters, which go
            // with the scene.
            struct Extracted
            {
                Rtx::Material mMaterial;
                std::vector<TextureRow> mRows;
                std::vector<std::string> mPaths;
            };
            Rtx::SceneIdentities identities;
            const auto extractOne = [&identities](std::optional<std::array<std::uint8_t, 4>> specularTexel,
                                        TextureRole normalRole, bool cutout = false) {
                osg::ref_ptr<osg::Geometry> quad = makeQuad();
                osg::StateSet& state = *quad->getOrCreateStateSet();
                paint(state, "textures/tx_a_steel.dds");

                osg::ref_ptr<osg::Image> normalMap = Testing::makeImage("", 2, 2);
                constexpr std::array<std::uint8_t, 4> heights{ 30, 90, 200, 120 };
                for (std::size_t texel = 0; texel < heights.size(); ++texel)
                {
                    std::uint8_t* const at = normalMap->data() + texel * 4;
                    at[0] = 128;
                    at[1] = 128;
                    at[2] = 255;
                    at[3] = heights[texel];
                }
                normalMap->setFileName("textures/tx_a_steel_nh.dds");
                paint(state, *normalMap, normalRole);
                if (specularTexel.has_value())
                {
                    osg::ref_ptr<osg::Image> specularMap = Testing::makeImage("", 2, 2);
                    for (std::size_t texel = 0; texel < 4; ++texel)
                        std::copy(specularTexel->begin(), specularTexel->end(), specularMap->data() + texel * 4);
                    specularMap->setFileName("textures/tx_a_steel_spec.dds");
                    paint(state, *specularMap, TextureRole::Specular);
                }
                if (cutout)
                    state.setAttributeAndModes(new osg::AlphaFunc(osg::AlphaFunc::GEQUAL, 0.5f));

                Rtx::SceneDesc scene(identities);
                WalkContext context{};
                SceneExtractor extractor(scene, context, sSubjectExtractorRoom, HoldTier::Shown);
                extractor.extract(*quad, osg::Matrixd::identity(), 0);

                EXPECT_EQ(scene.materials().getRows().size(), 1u);
                Extracted extracted{ .mMaterial = scene.materials().getRows().items().front(),
                    .mRows{ scene.textures().getRows().begin(), scene.textures().getRows().end() },
                    .mPaths{} };
                for (const TextureRow& row : extracted.mRows)
                    extracted.mPaths.emplace_back(pathOf(row));
                return extracted;
            };

            constexpr std::array<std::uint8_t, 4> grey{ 128, 128, 128, 255 };
            constexpr std::array<std::uint8_t, 4> metalRough{ 0, 200, 255, 255 };
            const auto [classic, classicRows, classicPaths] = extractOne(grey, TextureRole::NormalHeight);
            ASSERT_NE(classic.mNormal, sNoRow);
            EXPECT_EQ(classicPaths[classic.mNormal.at()], "textures/tx_a_steel_nh.dds");
            EXPECT_EQ(classicRows[classic.mNormal.at()].mEncoding, TextureEncoding::Normal);
            EXPECT_EQ(classicRows[classic.mDiffuse.at()].mEncoding, TextureEncoding::ConvertedColour);
            EXPECT_EQ(classicPaths[classic.mDiffuse.at()], "textures/tx_a_steel.dds|textures/tx_a_steel_spec.dds");
            ASSERT_NE(classic.mSpecular, sNoRow);
            EXPECT_EQ(classicPaths[classic.mSpecular.at()], "textures/tx_a_steel_spec.dds|textures/tx_a_steel.dds");
            EXPECT_EQ(classicRows[classic.mSpecular.at()].mEncoding, TextureEncoding::ConvertedSpecular);
            EXPECT_NE(std::get<FileTexture>(classicRows[classic.mSpecular.at()].mSource).mPartner, nullptr)
                << "the diffuse beside it";
            EXPECT_EQ(classicRows.size(), 3u);
            ASSERT_TRUE(classic.mRelief.has_value()) << "a normal map with its height";
            EXPECT_EQ(classic.mRelief->mLow, 30u);
            EXPECT_EQ(classic.mRelief->mHigh, 200u);
            EXPECT_TRUE(classic.getTraversed().mRelief) << "a relief of more than one height";

            const auto [read, readRows, readPaths] = extractOne(metalRough, TextureRole::Normal);
            ASSERT_NE(read.mNormal, sNoRow);
            ASSERT_NE(read.mSpecular, sNoRow);
            EXPECT_EQ(readPaths[read.mSpecular.at()], "textures/tx_a_steel_spec.dds");
            EXPECT_EQ(readRows[read.mSpecular.at()].mEncoding, TextureEncoding::Data);
            EXPECT_EQ(readRows[read.mDiffuse.at()].mEncoding, TextureEncoding::Colour) << "an authored base colour";
            EXPECT_EQ(readRows.size(), 3u);
            EXPECT_FALSE(read.mRelief.has_value()) << "a normal map without one";
            EXPECT_FALSE(read.getTraversed().mRelief);
            EXPECT_EQ(std::get<FileTexture>(readRows[read.mSpecular.at()].mSource).mPartner, nullptr);

            const auto [bare, bareRows, barePaths] = extractOne(std::nullopt, TextureRole::Normal);
            EXPECT_EQ(bare.mSpecular, sNoRow);
            EXPECT_EQ(bareRows[bare.mDiffuse.at()].mEncoding, TextureEncoding::Colour) << "no specular map, as painted";

            const auto [cut, cutRows, cutPaths] = extractOne(grey, TextureRole::NormalHeight, true);
            EXPECT_TRUE(cut.isCutout());
            EXPECT_FALSE(cut.mRelief.has_value()) << "a cutout, shifted where it shades and not where it is cut";

            // **The reader answers what the `_spec` map means**, so the frame reads none of its texels: grey is
            // classic, and a surface with none reads nothing of it.
            const auto readSpecular = [](std::optional<std::array<std::uint8_t, 4>> texel) {
                osg::ref_ptr<osg::Geometry> quad = makeQuad();
                osg::StateSet& state = *quad->getOrCreateStateSet();
                paint(state, "textures/tx_a_steel.dds");
                if (texel.has_value())
                {
                    osg::ref_ptr<osg::Image> specularMap = Testing::makeImage("", 2, 2);
                    for (std::size_t at = 0; at < 4; ++at)
                        std::copy(texel->begin(), texel->end(), specularMap->data() + at * 4);
                    specularMap->setFileName("textures/tx_a_steel_spec.dds");
                    paint(state, *specularMap, TextureRole::Specular);
                }
                PreparedModel model;
                ThreadContent content;
                TemplateWalk walk(nullptr);
                walk.read(*quad, ~0u, model, content);
                EXPECT_EQ(model.mParts.size(), 1u);
                return model.mParts.empty() ? std::optional<ImageFacts>() : model.mParts[0].mMaterial.mSpecularFacts;
            };
            const std::optional<ImageFacts> classicRead = readSpecular(grey);
            ASSERT_TRUE(classicRead.has_value());
            EXPECT_EQ(classicRead->mSpecularLayout, std::optional<SpecularLayout>(SpecularLayout::Classic));
            const std::optional<ImageFacts> metalRead = readSpecular(metalRough);
            ASSERT_TRUE(metalRead.has_value());
            EXPECT_EQ(metalRead->mSpecularLayout, std::optional<SpecularLayout>(SpecularLayout::MetalRoughness));
            EXPECT_FALSE(readSpecular(std::nullopt).has_value()) << "no specular map, nothing read of one";
        }

        /// **A diffuse paired with two classic `_spec` maps is two base colours**, one a pair: two quads
        /// over one diffuse image, each beside a grey `_spec` of its own, take two converted colour slots,
        /// each named for its pair, where a slot kept for the image alone handed the second quad the
        /// first pair's colour.
        TEST_F(RtxSceneExtractorTest, aDiffusePairedWithTwoClassicSpecularMapsIsTwoBaseColours)
        {
            Rtx::SceneIdentities identities;
            osg::ref_ptr<osg::Image> diffuse = new osg::Image;
            diffuse->setFileName("textures/tx_ore.dds");
            const auto grey = [](const char* name) {
                osg::ref_ptr<osg::Image> image = Testing::makeImage("", 2, 2);
                std::fill_n(image->data(), 16, static_cast<std::uint8_t>(128));
                image->setFileName(name);
                return image;
            };
            const osg::ref_ptr<osg::Image> first = grey("textures/tx_ore_a_spec.dds");
            const osg::ref_ptr<osg::Image> second = grey("textures/tx_ore_b_spec.dds");

            osg::ref_ptr<osg::Group> both = new osg::Group;
            for (const osg::ref_ptr<osg::Image>& specular : { first, second })
            {
                osg::ref_ptr<osg::Geometry> quad = makeQuad();
                paint(*quad->getOrCreateStateSet(), *diffuse);
                paint(*quad->getOrCreateStateSet(), *specular, TextureRole::Specular);
                both->addChild(quad);
            }

            Rtx::SceneDesc scene(identities);
            WalkContext context{};
            SceneExtractor extractor(scene, context, sSubjectExtractorRoom, HoldTier::Shown);
            extractor.extract(*both, osg::Matrixd::identity(), 0);

            ASSERT_EQ(scene.materials().getRows().size(), 2u);
            const auto& rows = scene.textures().getRows();
            const TextureIndex firstColour = scene.materials().getRows()[MaterialIndex(0)].mDiffuse;
            const TextureIndex secondColour = scene.materials().getRows()[MaterialIndex(1)].mDiffuse;
            ASSERT_NE(firstColour, sNoRow);
            ASSERT_NE(secondColour, sNoRow);
            EXPECT_NE(firstColour, secondColour);
            EXPECT_EQ(pathOf(rows[firstColour]), "textures/tx_ore.dds|textures/tx_ore_a_spec.dds");
            EXPECT_EQ(pathOf(rows[secondColour]), "textures/tx_ore.dds|textures/tx_ore_b_spec.dds");
            EXPECT_EQ(std::get<FileTexture>(rows[secondColour].mSource).mPartner, second);
        }

        /// A controller that shows a different sheet every frame, out of `mSheets`, on the unit the enchantment's
        /// glow uses, each in a texture made for the frame: one whose list the mirror cannot read, as it reads a
        /// `SceneUtil::GlowUpdater`'s and a `NifOsg::FlipController`'s.
        class FlipController : public SceneUtil::StateSetUpdater
        {
        public:
            std::vector<osg::ref_ptr<osg::Image>> mSheets;
            std::size_t mShown = 0;

            /// Unit one by number and not by `paint`, which appends: the walk hands the controller
            /// a copy of the node's own state set, which already carries the diffuse at nought.
            void setDefaults(osg::StateSet* stateset) override
            {
                stateset->setTextureAttributeAndModes(1, new osg::Texture2D(mSheets.front()), osg::StateAttribute::ON);
                stateset->setTextureAttribute(1,
                    new SceneUtil::TextureType(std::string(sTextureRoleNames.name(TextureRole::Environment))),
                    osg::StateAttribute::ON);
            }

            void apply(osg::StateSet* stateset, osg::NodeVisitor*) override
            {
                stateset->setTextureAttribute(
                    1, new osg::Texture2D(mSheets[mShown]), osg::StateAttribute::ON | osg::StateAttribute::OVERRIDE);
            }
        };

        osg::ref_ptr<FlipController> makeFlip()
        {
            osg::ref_ptr<FlipController> controller = new FlipController;
            for (std::size_t sheet = 0; sheet < 32; ++sheet)
            {
                osg::ref_ptr<osg::Image> image = new osg::Image;
                image->setFileName("textures/magicitem/caust" + std::to_string(sheet) + ".dds");
                controller->mSheets.push_back(image);
            }
            return controller;
        }

        /// The game's own update of `node`, frame `number` at `seconds` of the simulation: what consumes a
        /// controller's reset before the walk applies the controller to its own copy.
        void updateAt(osg::Node& node, const std::uint32_t number, const double seconds)
        {
            osg::ref_ptr<osg::FrameStamp> stamp = new osg::FrameStamp;
            stamp->setFrameNumber(number);
            stamp->setSimulationTime(seconds);
            osgUtil::UpdateVisitor update;
            update.setTraversalNumber(number);
            update.setFrameStamp(stamp);
            node.accept(update);
        }

        /// A shape wearing `state`: on the node the way `NifOsg` builds one, or on the drawable
        /// under it, which is the other place a walk can meet a state set.
        osg::ref_ptr<osg::Group> makeShape(osg::StateSet* state, const bool onDrawable = false)
        {
            osg::ref_ptr<osg::Geometry> quad = makeQuad();
            osg::ref_ptr<osg::Group> shape = new osg::Group;
            if (onDrawable)
                quad->setStateSet(state);
            else
                shape->setStateSet(state);
            shape->addChild(quad);
            return shape;
        }

        osg::ref_ptr<osg::StateSet> shapeState()
        {
            osg::ref_ptr<osg::StateSet> state = new osg::StateSet;
            paint(*state, "textures/w_sword.dds");
            state->setAttribute(new SceneUtil::Material, osg::StateAttribute::ON);
            return state;
        }

        /// An animated material keeps every texture it has worn, so a controller cycling thirty-two sheets it does
        /// not list takes no slot and gives none back after the first cycle; the material's death lets them all go.
        /// **The sheets cycle beside a diffuse that stays**, the shape of the game's glow: a ring sized for the cycle
        /// alone would drop and retake the sheet due next from the second cycle on.
        TEST_F(RtxSceneExtractorTest, anAnimatedMaterialKeepsEveryTextureItHasWorn)
        {
            osg::ref_ptr<FlipController> controller = makeFlip();
            osg::ref_ptr<osg::Group> node = makeShape(shapeState());
            node->addUpdateCallback(controller);

            osgUtil::UpdateVisitor update;
            for (std::uint32_t frame = 1; frame <= 72; ++frame)
            {
                controller->mShown = (frame - 1) % 32;
                update.setTraversalNumber(frame);
                node->accept(update);

                mScene.clearPlacement();
                walk(*node, 0, frame);

                ASSERT_EQ(mScene.materials().getRows().size(), 1u) << "on frame " << frame;
                EXPECT_EQ(mScene.materials().getRows()[MaterialIndex(0)].mDiffuse, TextureIndex(0))
                    << "on frame " << frame;
                EXPECT_EQ(mScene.materials().getRows()[MaterialIndex(0)].mEnvironment,
                    TextureIndex(static_cast<std::uint32_t>(controller->mShown + 1)))
                    << "the sheet shown on frame " << frame;

                // The diffuse and a slot per distinct sheet as each is first shown, and none given
                // back: on the second time round every slot is already there.
                const std::size_t worn = std::min<std::size_t>(frame, 32) + 1;
                EXPECT_EQ(mScene.textures().getRows().size(), worn) << "on frame " << frame;
                EXPECT_EQ(mScene.textures().getLiveCount(), worn) << "on frame " << frame;
                if (frame > 32)
                {
                    EXPECT_TRUE(mScene.textures().getArrived().empty()) << "a sheet arrived again on frame " << frame;
                    EXPECT_TRUE(mScene.textures().getFreed().empty()) << "a sheet was given back on frame " << frame;
                }

                mExtractor.retire();
                mScene.clearArrivals();
            }

            // The material goes, and every sheet with it.
            node->removeChild(0, 1);
            mScene.clearPlacement();
            walk(*node, 0, 73);
            mExtractor.retire();

            for (const TextureIndex slot : everyRow<TextureIndex>(33))
                EXPECT_FALSE(mScene.textures().isLive(slot)) << "slot " << slot.at() << " outlived the material";
        }

        /// A flipbook as `NifOsg` builds one from a `NiFlipController`: `count` frames, each a file `name` numbers,
        /// turned on `unit` once a second of the walk's clock, so a walk a second shows the next frame.
        struct Flipbook
        {
            std::vector<osg::ref_ptr<osg::Texture2D>> mFrames;
            osg::ref_ptr<NifOsg::FlipController> mController;

            Flipbook(const std::int32_t unit, const std::size_t count, const std::string& name)
            {
                for (std::size_t frame = 0; frame < count; ++frame)
                {
                    osg::ref_ptr<osg::Image> image = new osg::Image;
                    image->setFileName("textures/" + name + std::to_string(frame) + ".dds");
                    osg::ref_ptr<osg::Texture2D> texture = new osg::Texture2D(image);
                    texture->setWrap(osg::Texture::WRAP_S, osg::Texture::REPEAT);
                    texture->setWrap(osg::Texture::WRAP_T, osg::Texture::REPEAT);
                    mFrames.push_back(texture);
                }
                mController = new NifOsg::FlipController(unit, 1.0f, mFrames);
                mController->setSource(std::make_shared<SceneUtil::FrameTimeSource>());

                // Each frame bound once already, as a played flipbook's are after its first lap: OpenSceneGraph grows
                // a texture's list of the state sets it is bound in at its first binding, off the heap.
                const osg::ref_ptr<osg::StateSet> bound = new osg::StateSet;
                for (const osg::ref_ptr<osg::Texture2D>& frame : mFrames)
                    bound->setTextureAttribute(0, frame);
            }
        };

        /// **A flipbook's every frame is held from its material's first frame**, by the scene's material, at its tier
        /// and asked as the map it turns is, so each stands before the flipbook turns to it (GitHub issue 93: a
        /// replacer's 37 lightning sheets, each met as the flipbook reached it, drew the stand-in's grey over an
        /// additive surface until its file was read).
        ///
        /// 48 frames, more than an animated material keeps of what it has worn (`Worn::sMost`, 41): met as worn, the
        /// 42nd dropped the first, counted, and the second lap took it up again. Two laps and four frames, a frame a
        /// walk; then the controller swapped for one of three frames, whose own the material holds in their place;
        /// then the material gone, and every frame with it.
        TEST_F(RtxSceneExtractorTest, aFlipbooksEveryFrameIsHeldFromItsMaterialsFirstFrame)
        {
            constexpr std::size_t count = 48;
            const Flipbook lightning(0, count, "lightning_");

            osg::ref_ptr<osg::StateSet> state = new osg::StateSet;
            paint(*state, *lightning.mFrames.front()->getImage());
            state->setAttribute(new SceneUtil::Material, osg::StateAttribute::ON);
            osg::ref_ptr<osg::Group> node = makeShape(state);
            node->addUpdateCallback(lightning.mController);

            const TextureTable& textures = mScene.textures();
            const MaterialIndex material(0);
            for (std::uint32_t frame = 1; frame <= 2 * count + 4; ++frame)
            {
                SCOPED_TRACE("frame " + std::to_string(frame));
                mScene.clearPlacement();

                ExtractionStats stats;
                const std::size_t spent = Testing::allocationsIn([&] { stats = walk(*node, 0, frame); });
                if (frame > 1)
                {
                    EXPECT_EQ(spent, 0u) << "a flipbook turning reached the heap";
                }
                EXPECT_EQ(stats.mWornBeyondKept, 0u);

                // The frames in the controller's order, taken before the map that shows one of them: slot `n` is
                // frame `n`, and the diffuse is the one the clock stands on.
                ASSERT_EQ(mScene.materials().getRows().size(), 1u);
                EXPECT_EQ(mScene.materials().getRows()[material].mDiffuse,
                    TextureIndex(static_cast<std::uint32_t>((frame - 1) % count)));
                EXPECT_EQ(textures.getRows().size(), count);
                EXPECT_EQ(textures.getLiveCount(), count);

                const std::span<const MaterialFrame> held = mScene.materials().getFrames(material);
                ASSERT_EQ(held.size(), count);
                for (std::uint32_t at = 0; at < count; ++at)
                {
                    EXPECT_EQ(held[at], (MaterialFrame{ .mTexture = TextureIndex(at), .mUnit = std::uint8_t{ 0 } }))
                        << "frame " << at;
                    // The placement's tier, and asked: at level 0, an image of no size.
                    EXPECT_EQ(textures.getTier(TextureIndex(at)), HoldTier::Shown) << "frame " << at;
                    EXPECT_FALSE(textures.getRows()[TextureIndex(at)].mAsks.empty()) << "frame " << at;
                }
                if (frame > 1)
                {
                    EXPECT_TRUE(textures.getArrived().empty()) << "a frame arrived as the flipbook turned to it";
                    EXPECT_TRUE(textures.getFreed().empty());
                }

                mExtractor.retire();
                mScene.clearArrivals();
                runWorld(1.0);
            }

            // **Another controller's frames in their place**, the new taken before the old are given back: three
            // slots past the 48, the old all gone. The clock stands on 100 seconds, frame 100 mod 3.
            const Flipbook sparks(0, 3, "sparks_");
            node->removeUpdateCallback(lightning.mController);
            node->addUpdateCallback(sparks.mController);
            mScene.clearPlacement();
            walk(*node, 0, 2 * count + 5);
            mExtractor.retire();

            ASSERT_EQ(mScene.materials().getRows().size(), 1u);
            EXPECT_EQ(mScene.materials().getRows()[material].mDiffuse, TextureIndex(count + 1));
            const std::span<const MaterialFrame> swapped = mScene.materials().getFrames(material);
            ASSERT_EQ(swapped.size(), 3u);
            for (std::uint32_t at = 0; at < 3; ++at)
                EXPECT_EQ(
                    swapped[at], (MaterialFrame{ .mTexture = TextureIndex(count + at), .mUnit = std::uint8_t{ 0 } }));
            EXPECT_EQ(textures.getLiveCount(), 3u);
            for (const TextureIndex slot : everyRow<TextureIndex>(count))
                EXPECT_FALSE(textures.isLive(slot)) << "slot " << slot.at() << " outlived its flipbook";

            // The material goes, and every frame with it.
            node->removeChild(0, 1);
            mScene.clearPlacement();
            walk(*node, 0, 2 * count + 6);
            mExtractor.retire();
            EXPECT_EQ(textures.getLiveCount(), 0u);
        }

        /// **A frame is asked through the unit its map is read through, and one read by direction through none**: a
        /// flipbook that turns a dark map bound at unit one, one that turns an environment map there, and one that
        /// turns a normal map there, which is read at the diffuse's place, unit nought. Each material's four frames
        /// ahead of its diffuse: slots 0 to 3 and 4, 5 to 8 and 9, 10 to 13 and 14.
        TEST_F(RtxSceneExtractorTest, aFlipbooksFramesAreReadThroughTheUnitOfTheMapItTurns)
        {
            const Flipbook dark(1, 4, "dark_");
            const Flipbook sheet(1, 4, "sheet_");
            const Flipbook relief(1, 4, "relief_");

            osg::ref_ptr<osg::Group> root = new osg::Group;
            const auto add = [&](const Flipbook& flipbook, const TextureRole role, const std::string_view diffuse) {
                osg::ref_ptr<osg::StateSet> state = new osg::StateSet;
                paint(*state, diffuse);
                paint(*state, *flipbook.mFrames.front()->getImage(), role);
                state->setAttribute(new SceneUtil::Material, osg::StateAttribute::ON);
                osg::ref_ptr<osg::Group> node = makeShape(state);
                node->addUpdateCallback(flipbook.mController);
                root->addChild(node);
            };
            add(dark, TextureRole::Dark, "textures/tx_wall.dds");
            add(sheet, TextureRole::Environment, "textures/w_sword.dds");
            add(relief, TextureRole::Normal, "textures/tx_rock.dds");

            walk(*root);

            const auto materials = mScene.materials().getRows();
            ASSERT_EQ(materials.size(), 3u);
            EXPECT_EQ(materials[MaterialIndex(0)].mDark, TextureIndex(0));
            EXPECT_EQ(materials[MaterialIndex(0)].mDiffuse, TextureIndex(4));
            EXPECT_EQ(materials[MaterialIndex(1)].mEnvironment, TextureIndex(5));
            EXPECT_EQ(materials[MaterialIndex(1)].mDiffuse, TextureIndex(9));
            EXPECT_EQ(materials[MaterialIndex(2)].mNormal, TextureIndex(10));
            EXPECT_EQ(materials[MaterialIndex(2)].mDiffuse, TextureIndex(14));

            const std::span<const MaterialFrame> darks = mScene.materials().getFrames(MaterialIndex(0));
            const std::span<const MaterialFrame> sheets = mScene.materials().getFrames(MaterialIndex(1));
            const std::span<const MaterialFrame> reliefs = mScene.materials().getFrames(MaterialIndex(2));
            ASSERT_EQ(darks.size(), 4u);
            ASSERT_EQ(sheets.size(), 4u);
            ASSERT_EQ(reliefs.size(), 4u);
            for (std::uint32_t at = 0; at < 4; ++at)
            {
                EXPECT_EQ(darks[at], (MaterialFrame{ .mTexture = TextureIndex(at), .mUnit = std::uint8_t{ 1 } }))
                    << "frame " << at;
                EXPECT_EQ(sheets[at], (MaterialFrame{ .mTexture = TextureIndex(5 + at), .mUnit = std::nullopt }))
                    << "frame " << at;
                EXPECT_EQ(reliefs[at], (MaterialFrame{ .mTexture = TextureIndex(10 + at), .mUnit = std::uint8_t{ 0 } }))
                    << "frame " << at;
            }
        }

        /// **A material holds 256 frames ahead and says the first it does not**: a flipbook of 257, whose last
        /// arrives as the flipbook turns to it, as every frame did before any was held ahead.
        TEST_F(RtxSceneExtractorTest, aFlipbookPastWhatAMaterialHoldsAheadIsSaidOnce)
        {
            constexpr std::size_t count = MaterialTable::sFramesMost + 1;
            const Flipbook lengthy(0, count, "lengthy_");

            osg::ref_ptr<osg::StateSet> state = new osg::StateSet;
            paint(*state, *lengthy.mFrames.front()->getImage());
            state->setAttribute(new SceneUtil::Material, osg::StateAttribute::ON);
            osg::ref_ptr<osg::Group> node = makeShape(state);
            node->addUpdateCallback(lengthy.mController);

            const TextureTable& textures = mScene.textures();
            for (std::uint32_t frame = 1; frame <= 2; ++frame)
            {
                SCOPED_TRACE("frame " + std::to_string(frame));
                mScene.clearPlacement();
                walk(*node, 0, frame);
                mExtractor.retire();

                EXPECT_EQ(mScene.materials().getFrames(MaterialIndex(0)).size(), 256u);
                EXPECT_EQ(textures.getLiveCount(), 256u);
                EXPECT_EQ(mScene.refusals().count(Refused::Texture), 1u);
                runWorld(1.0);
            }

            // The clock on 256 seconds: the frame no hold reached, a slot of its own as it is shown.
            runWorld(254.0);
            mScene.clearPlacement();
            walk(*node, 0, 3);
            mExtractor.retire();
            EXPECT_EQ(mScene.materials().getRows()[MaterialIndex(0)].mDiffuse, TextureIndex(256));
            EXPECT_EQ(mScene.materials().getFrames(MaterialIndex(0)).size(), 256u);
            EXPECT_EQ(textures.getLiveCount(), 257u);
            EXPECT_EQ(mScene.refusals().count(Refused::Texture), 1u);
        }

        /// **An enchanted glow's every sheet is held from its material's first frame**, as a flipbook's frames are:
        /// `SceneUtil::addEnchantedGlow`'s thirty-two, turned sixteen a second on the unit after the diffuse and read
        /// by direction, so through no unit. Met as each was shown, a sheet's first frame drew no glow at all, its slot
        /// standing in for a map that is not a base colour: 31 of an enchanted weapon's first 120 frames. A frame a
        /// sixteenth of a second, a lap and a quarter: slot `n` is sheet `n`, and the diffuse the slot past them.
        TEST_F(RtxSceneExtractorTest, anEnchantedGlowsEverySheetIsHeldFromItsMaterialsFirstFrame)
        {
            const VFS::Manager vfs;
            Resource::ResourceSystem resources(&vfs, 1.0, nullptr);
            resources.getSceneManager()->setModelPrograms(Resource::ModelPrograms::Omitted);

            osg::ref_ptr<osg::Group> sword = makeShape(shapeState());
            const osg::ref_ptr<SceneUtil::GlowUpdater> glow
                = SceneUtil::addEnchantedGlow(sword, &resources, osg::Vec4f(0.0f, 0.0f, 1.0f, 1.0f), -1.0f);
            ASSERT_EQ(glow->getTexUnit(), 1) << "the glow's unit is the one after the diffuse";
            constexpr std::uint32_t count = 32;
            ASSERT_EQ(glow->getTextures().size(), count);

            // The archives here are empty, so every sheet is the image manager's one stand-in: each given a file of
            // its own.
            for (std::uint32_t at = 0; at < count; ++at)
            {
                osg::ref_ptr<osg::Image> image = new osg::Image;
                image->setFileName("textures/magicitem/caust" + std::to_string(at) + ".dds");
                glow->getTextures()[at]->setImage(image);
            }

            const TextureTable& textures = mScene.textures();
            const MaterialIndex material(0);
            for (std::uint32_t frame = 1; frame <= count + count / 4; ++frame)
            {
                SCOPED_TRACE("frame " + std::to_string(frame));
                const double seconds = (frame - 1) / 16.0;
                updateAt(*sword, frame, seconds);
                runWorld(seconds - mWorldSeconds);

                mScene.clearPlacement();
                ExtractionStats stats;
                const std::size_t spent = Testing::allocationsIn([&] { stats = walk(*sword, 0, frame); });
                // From the second lap: OpenSceneGraph grows a texture's list of the state sets it is bound in at its
                // first binding in the walk's copy, off the heap (`Flipbook`).
                if (frame > count)
                {
                    EXPECT_EQ(spent, 0u) << "a glow turning reached the heap";
                }
                EXPECT_EQ(stats.mWornBeyondKept, 0u);

                ASSERT_EQ(mScene.materials().getRows().size(), 1u);
                EXPECT_EQ(mScene.materials().getRows()[material].mEnvironment, TextureIndex((frame - 1) % count));
                EXPECT_EQ(mScene.materials().getRows()[material].mDiffuse, TextureIndex(count));
                EXPECT_EQ(textures.getRows().size(), count + 1);
                EXPECT_EQ(textures.getLiveCount(), count + 1);

                const std::span<const MaterialFrame> held = mScene.materials().getFrames(material);
                ASSERT_EQ(held.size(), count);
                for (std::uint32_t at = 0; at < count; ++at)
                {
                    EXPECT_EQ(held[at], (MaterialFrame{ .mTexture = TextureIndex(at), .mUnit = std::nullopt }))
                        << "sheet " << at;
                    EXPECT_EQ(textures.getTier(TextureIndex(at)), HoldTier::Shown) << "sheet " << at;
                }
                if (frame > 1)
                {
                    EXPECT_TRUE(textures.getArrived().empty()) << "a sheet arrived as the glow turned to it";
                    EXPECT_TRUE(textures.getFreed().empty());
                }

                mExtractor.retire();
                mScene.clearArrivals();
            }
        }

        /// What `MWRender::TransparencyUpdater` does: sets its blend and its two uniforms up, and
        /// writes the fade every frame with no test that the uniform is there.
        class FadeController : public SceneUtil::StateSetUpdater
        {
        public:
            float mFade = 1.0f;

            void setDefaults(osg::StateSet* stateset) override
            {
                stateset->setAttributeAndModes(new osg::BlendFunc, osg::StateAttribute::ON);
                stateset->addUniform(new osg::Uniform("alpha", 1.0f));
                stateset->addUniform(new osg::Uniform("actorFade", 1.0f));
            }

            void apply(osg::StateSet* stateset, osg::NodeVisitor*) override
            {
                stateset->getUniform("actorFade")->set(mFade);
            }
        };

        /// **A flipbook beside another controller is found inside their composite, and a flipbook turns only the map
        /// its own link states.** `NifOsg` hangs one `SceneUtil::CompositeStateSetUpdater` on a node of two state-set
        /// controllers and more, which a cast of the node's callback to the flip controller missed: the first shape's
        /// four frames are held, slots 0 to 3, its diffuse the first of them. The second flipbook stands on a group
        /// whose child states the unit again with a map of its own, so the flipbook turns nothing the surface reads
        /// and none of its frames is taken: the child's map is slot 4, and the table holds five.
        TEST_F(RtxSceneExtractorTest, aFlipbookIsFoundInACompositeAndTurnsOnlyWhatItsOwnLinkStates)
        {
            const Flipbook beside(0, 4, "beside_");
            const Flipbook above(0, 4, "above_");

            osg::ref_ptr<osg::Group> root = new osg::Group;

            osg::ref_ptr<osg::StateSet> state = new osg::StateSet;
            paint(*state, *beside.mFrames.front()->getImage());
            state->setAttribute(new SceneUtil::Material, osg::StateAttribute::ON);
            osg::ref_ptr<osg::Group> faded = makeShape(state);
            osg::ref_ptr<SceneUtil::CompositeStateSetUpdater> both = new SceneUtil::CompositeStateSetUpdater;
            both->addController(new FadeController);
            both->addController(beside.mController);
            faded->addUpdateCallback(both);
            root->addChild(faded);

            osg::ref_ptr<osg::Group> group = new osg::Group;
            paint(*group->getOrCreateStateSet(), *above.mFrames.front()->getImage());
            group->addUpdateCallback(above.mController);
            osg::ref_ptr<osg::StateSet> own = new osg::StateSet;
            paint(*own, "textures/tx_own.dds");
            own->setAttribute(new SceneUtil::Material, osg::StateAttribute::ON);
            group->addChild(makeShape(own));
            root->addChild(group);

            walk(*root);

            const auto materials = mScene.materials().getRows();
            ASSERT_EQ(materials.size(), 2u);
            EXPECT_EQ(materials[MaterialIndex(0)].mDiffuse, TextureIndex(0));
            EXPECT_EQ(materials[MaterialIndex(1)].mDiffuse, TextureIndex(4));
            EXPECT_TRUE(materials[MaterialIndex(1)].mAnimated) << "what stands under a controller is animated by it";

            const std::span<const MaterialFrame> held = mScene.materials().getFrames(MaterialIndex(0));
            ASSERT_EQ(held.size(), 4u);
            for (std::uint32_t at = 0; at < 4; ++at)
                EXPECT_EQ(held[at], (MaterialFrame{ .mTexture = TextureIndex(at), .mUnit = std::uint8_t{ 0 } }))
                    << "frame " << at;
            EXPECT_TRUE(mScene.materials().getFrames(MaterialIndex(1)).empty())
                << "frames held for a map the flipbook's link does not state";
            EXPECT_EQ(mScene.textures().getLiveCount(), 5u);
        }

        /// **A material holds four flipbooks' frames, and a fifth's arrive as it turns to them**
        /// (`sFlipbooksMost`): five flip controllers in one composite, each turning a map of its own through two
        /// frames, on units nought to four. The first four's eight frames are held, slots 0 to 7, each read through
        /// its map's unit; the fifth's, the emissive map's, are met as shown, slot 8 on the first frame and slot 9 a
        /// second later, the material keeping the one it wore.
        TEST_F(RtxSceneExtractorTest, aMaterialHoldsFourFlipbooksAndAFifthsFramesArriveAsItTurns)
        {
            constexpr std::array roles{ TextureRole::Diffuse, TextureRole::Dark, TextureRole::Detail,
                TextureRole::Decal, TextureRole::Emissive };
            std::vector<Flipbook> flipbooks;
            flipbooks.reserve(roles.size());
            osg::ref_ptr<osg::StateSet> state = new osg::StateSet;
            osg::ref_ptr<SceneUtil::CompositeStateSetUpdater> all = new SceneUtil::CompositeStateSetUpdater;
            for (std::size_t at = 0; at < roles.size(); ++at)
            {
                const Flipbook& flipbook
                    = flipbooks.emplace_back(static_cast<std::int32_t>(at), 2, "turned_" + std::to_string(at) + "_");
                paint(*state, *flipbook.mFrames.front()->getImage(), roles[at]);
                all->addController(flipbook.mController);
            }
            state->setAttribute(new SceneUtil::Material, osg::StateAttribute::ON);
            osg::ref_ptr<osg::Group> node = makeShape(state);
            node->addUpdateCallback(all);

            const MaterialIndex material(0);
            for (std::uint32_t frame = 0; frame < 2; ++frame)
            {
                SCOPED_TRACE("frame " + std::to_string(frame));
                mScene.clearPlacement();
                walk(*node, 0, frame + 1);
                mExtractor.retire();

                ASSERT_EQ(mScene.materials().getRows().size(), 1u);
                const Material& row = mScene.materials().getRows()[material];
                EXPECT_EQ(row.mDiffuse, TextureIndex(0 + frame));
                EXPECT_EQ(row.mDark, TextureIndex(2 + frame));
                EXPECT_EQ(row.mDetail, TextureIndex(4 + frame));
                EXPECT_EQ(row.mDecal, TextureIndex(6 + frame));
                EXPECT_EQ(row.mEmissive, TextureIndex(8 + frame));

                const std::span<const MaterialFrame> held = mScene.materials().getFrames(material);
                ASSERT_EQ(held.size(), 8u);
                for (std::uint32_t at = 0; at < 8; ++at)
                    EXPECT_EQ(held[at],
                        (MaterialFrame{ .mTexture = TextureIndex(at), .mUnit = static_cast<std::uint8_t>(at / 2) }))
                        << "frame " << at;
                EXPECT_EQ(mScene.textures().getLiveCount(), 9u + frame);
                runWorld(1.0);
            }
        }

        /// A fade that arrives after a glow finds its own defaults, both apply, and nothing the fade set stays
        /// once it goes. **What an actor casting and then going invisible does**: the glow rides the root's update
        /// chain and the fade its cull chain, so the fade must not assume the glow's state set has an `actorFade`.
        TEST_F(RtxSceneExtractorTest, aFadeAfterAGlowFindsItsOwnDefaultsAndLeavesNothingWhenItGoes)
        {
            osg::ref_ptr<FlipController> glow = makeFlip();
            osg::ref_ptr<FadeController> fade = new FadeController;
            fade->mFade = 0.25f;

            osg::ref_ptr<osg::Group> root = makeShape(shapeState());
            root->addUpdateCallback(glow);

            osgUtil::UpdateVisitor update;
            const auto frame = [&](std::uint32_t number) {
                glow->mShown = number - 1;
                update.setTraversalNumber(number);
                root->accept(update);

                mScene.clearPlacement();
                walk(*root, 0, number);
                mExtractor.retire();
                mScene.clearArrivals();

                EXPECT_EQ(mScene.materials().getRows().items().front().mEnvironment,
                    TextureIndex(static_cast<std::uint32_t>(glow->mShown + 1)))
                    << "the glow on frame " << number;
                return mScene.placements().getRows().items().front().mInstance.mOpacity;
            };

            EXPECT_EQ(frame(1), 1.0f);

            root->addCullCallback(fade);
            EXPECT_EQ(frame(2), 0.25f) << "the fade that arrived after the glow";
            EXPECT_EQ(frame(3), 0.25f);

            root->removeCullCallback(fade);
            EXPECT_EQ(frame(4), 1.0f) << "a fade that went, still applied";
        }

        /// **A spell's glow ends when the game says, and a glow given a new colour wears it.** Open and Lock put
        /// `SceneUtil::addEnchantedGlow` on a door for a second; the next spell recolours an enchantment's. Both
        /// change the defaults by `StateSetUpdater::reset`, which the node's update consumes before the walk applies
        /// the updater to its own copy, so the copy hears it by the updater's generation.
        TEST_F(RtxSceneExtractorTest, aSpellCastGlowEndsWhenTheGameSaysAndARecolouredGlowWearsItsColour)
        {
            const VFS::Manager vfs;
            Resource::ResourceSystem resources(&vfs, 1.0, nullptr);

            // The ray tracer compiles none of the rasterizer's shaders, and neither does this.
            resources.getSceneManager()->setModelPrograms(Resource::ModelPrograms::Omitted);

            const auto frame = [&](osg::Group& root, std::uint32_t number, double seconds) {
                updateAt(root, number, seconds);
                runWorld(seconds - mWorldSeconds);
                mScene.clearPlacement();
                walk(root, 0, number);
                mExtractor.retire();
                mScene.clearArrivals();
                return mScene.materials().getRows()[mScene.placements().getRows().items().front().mInstance.mMaterial];
            };

            // A glow of a second, from ten seconds in: the node's update starts its clock at ten
            // and ends it on the first frame past eleven.
            osg::ref_ptr<osg::Group> door = makeShape(shapeState());
            SceneUtil::addEnchantedGlow(door, &resources, osg::Vec4f(1.0f, 0.0f, 0.0f, 1.0f), 1.0f);

            // The archives here are empty, so every sheet is the image manager's one stand-in,
            // which has no name the texture table would take. Named, it stands in for all of them.
            const auto* sheet = static_cast<const osg::Texture2D*>(
                door->getStateSet()->getTextureAttribute(1, osg::StateAttribute::TEXTURE));
            ASSERT_NE(sheet, nullptr) << "the glow's unit is the one after the diffuse";
            const_cast<osg::Image*>(sheet->getImage())->setFileName("textures/magicitem/caust00.dds");
            // The sheets held ahead for as long as the glow turns them, thirty-two of the one image here, and given
            // back with it: the updater stays on the door, turning nothing.
            const auto sheetsHeld = [&] {
                return mScene.materials()
                    .getFrames(mScene.placements().getRows().items().front().mInstance.mMaterial)
                    .size();
            };
            EXPECT_NE(frame(*door, 1, 10.0).mEnvironment, sNoRow) << "the glow the spell put on";
            EXPECT_EQ(sheetsHeld(), 32u);
            EXPECT_NE(frame(*door, 2, 10.5).mEnvironment, sNoRow) << "half way through";
            EXPECT_EQ(sheetsHeld(), 32u);
            EXPECT_EQ(frame(*door, 3, 11.5).mEnvironment, sNoRow) << "ended on the frame the game ended it";
            EXPECT_EQ(sheetsHeld(), 0u);
            EXPECT_EQ(mScene.textures().getLiveCount(), 1u) << "the door's own map, and no sheet";
            EXPECT_EQ(frame(*door, 4, 12.0).mEnvironment, sNoRow) << "and it stays ended";

            // A permanent glow recoloured: one and nought decode to themselves, so the colours are
            // exact.
            osg::ref_ptr<osg::Group> sword = makeShape(shapeState());
            osg::ref_ptr<SceneUtil::GlowUpdater> glow
                = SceneUtil::addEnchantedGlow(sword, &resources, osg::Vec4f(1.0f, 0.0f, 0.0f, 1.0f), -1.0f);
            EXPECT_EQ(frame(*sword, 5, 13.0).mEnvironmentColour, osg::Vec3f(1.0f, 0.0f, 0.0f));
            glow->setColor(osg::Vec4f(0.0f, 0.0f, 1.0f, 1.0f));
            EXPECT_EQ(frame(*sword, 6, 13.5).mEnvironmentColour, osg::Vec3f(0.0f, 0.0f, 1.0f))
                << "the new colour on the frame it was given";

            // **A glow that ends on a shape stating nothing else leaves a surface nothing describes, and its sheets
            // go all the same**: read past the description, they stood for as long as the shape did.
            osg::ref_ptr<osg::Group> bare = makeShape(new osg::StateSet);
            SceneUtil::addEnchantedGlow(bare, &resources, osg::Vec4f(1.0f, 0.0f, 0.0f, 1.0f), 1.0f);
            EXPECT_NE(frame(*bare, 7, 20.0).mEnvironment, sNoRow);
            EXPECT_EQ(sheetsHeld(), 32u);
            EXPECT_EQ(frame(*bare, 8, 21.5).mEnvironment, sNoRow);
            EXPECT_EQ(sheetsHeld(), 0u);
            EXPECT_EQ(mScene.textures().getLiveCount(), 0u) << "a sheet outlived the glow that turned it";
        }

        /// A material read once keeps every map it names for as long as it stands. The walk's own
        /// hold on an image goes on the frame after the material arrived, so the row's is the one
        /// that lasts — and a map the row does not hold is freed under it, its slot handed to the
        /// next texture that arrives.
        TEST_F(RtxSceneExtractorTest, aMaterialReadOnceKeepsItsEnvironmentAndDarkMaps)
        {
            osg::ref_ptr<osg::Geometry> quad = makeQuad();
            osg::StateSet& state = *quad->getOrCreateStateSet();
            paint(state, "textures/a_glass.dds");
            paint(state, "textures/tx_6th_dark.dds", TextureRole::Dark);
            paint(state, "textures/vfx_alt_envir.dds", TextureRole::Environment);

            for (std::uint32_t frame = 1; frame <= 6; ++frame)
            {
                mScene.clearPlacement();
                walk(*quad, 0, frame);

                ASSERT_EQ(mScene.materials().getRows().size(), 1u) << "on frame " << frame;
                const Rtx::Material& material = mScene.materials().getRows()[MaterialIndex(0)];
                EXPECT_EQ(material.mDiffuse, TextureIndex(0));
                EXPECT_EQ(material.mEnvironment, TextureIndex(1));
                EXPECT_EQ(material.mDark, TextureIndex(2));
                EXPECT_EQ(mScene.textures().getLiveCount(), 3u) << "on frame " << frame;
                EXPECT_TRUE(mScene.textures().getFreed().empty()) << "a map was given back on frame " << frame;

                mExtractor.retire();
                mScene.clearArrivals();
            }
        }

        /// A glow the game puts on an instance's root is read into the shape under it, whose state set every
        /// instance of the model shares, so a shape under an animated state set is animated and keyed on its own
        /// node: the enchanted sword's sheet cycles, the plain sword beside it wears none.
        ///
        /// **Both places a walk meets a state set**: the chain carries the answer, and a drawable's link is last.
        TEST_F(RtxSceneExtractorTest, aGlowAboveAShapeAnimatesItAndLeavesTheSameShapeElsewhereAlone)
        {
            for (const bool onDrawable : { false, true })
            {
                Rtx::SceneIdentities identities;
                Rtx::SceneDesc scene(identities);
                SceneExtractor extractor(scene, mContext, sSubjectExtractorRoom, HoldTier::Shown);

                osg::ref_ptr<osg::StateSet> shared = shapeState();

                osg::ref_ptr<FlipController> controller = makeFlip();
                osg::ref_ptr<osg::Group> enchanted = new osg::Group;
                enchanted->addChild(makeShape(shared, onDrawable));
                enchanted->addUpdateCallback(controller);

                osg::ref_ptr<osg::Group> plain = new osg::Group;
                plain->addChild(makeShape(shared, onDrawable));

                osg::ref_ptr<osg::Group> both = new osg::Group;
                both->addChild(plain);
                both->addChild(enchanted);

                const char* const where = onDrawable ? " with the state set on the drawable" : "";

                osgUtil::UpdateVisitor update;
                for (std::uint32_t frame = 1; frame <= 40; ++frame)
                {
                    controller->mShown = (frame - 1) % 32;
                    update.setTraversalNumber(frame);
                    both->accept(update);

                    scene.clearPlacement();
                    extractor.extract(*both, osg::Matrixd::identity(), 0, WalkTold{ .mFrame = frame });

                    ASSERT_EQ(scene.materials().getRows().size(), 2u) << "on frame " << frame << where;
                    ASSERT_EQ(scene.placements().getRows().size(), 2u) << "on frame " << frame << where;

                    const Rtx::MaterialIndex plainMaterial
                        = scene.placements().getRows()[PlacementIndex(0)].mInstance.mMaterial;
                    const Rtx::MaterialIndex glowingMaterial
                        = scene.placements().getRows()[PlacementIndex(1)].mInstance.mMaterial;
                    ASSERT_NE(plainMaterial, glowingMaterial) << "on frame " << frame << where;

                    const Rtx::Material& glowing = scene.materials().getRows()[glowingMaterial];
                    EXPECT_TRUE(glowing.mAnimated) << "on frame " << frame << where;
                    EXPECT_EQ(glowing.mEnvironment, TextureIndex(static_cast<std::uint32_t>(controller->mShown + 1)))
                        << "the sheet shown on frame " << frame << where;

                    const Rtx::Material& bare = scene.materials().getRows()[plainMaterial];
                    EXPECT_FALSE(bare.mAnimated) << "on frame " << frame << where;
                    EXPECT_EQ(bare.mEnvironment, Rtx::sNoRow) << "on frame " << frame << where;
                    EXPECT_EQ(bare.mDiffuse, glowing.mDiffuse) << "on frame " << frame << where;

                    extractor.retire();
                    scene.clearArrivals();
                }
            }
        }

        /// **A shape under a glow wears the state set the game puts on it now.** The material is
        /// read each frame its chain stands under a controller, so a shape whose state set the game
        /// replaces (an item's model swapped under its enchantment) wears the new one from the frame
        /// it is put on, and still shows the glow's sheet of that frame.
        TEST_F(RtxSceneExtractorTest, aShapeUnderAGlowWearsTheStateSetTheGameReplacedItWith)
        {
            osg::ref_ptr<FlipController> controller = makeFlip();
            osg::ref_ptr<osg::Group> shape = makeShape(shapeState());
            osg::ref_ptr<osg::Group> enchanted = new osg::Group;
            enchanted->addChild(shape);
            enchanted->addUpdateCallback(controller);

            osg::ref_ptr<osg::StateSet> replaced = new osg::StateSet;
            paint(*replaced, "textures/w_axe.dds");
            replaced->setAttribute(new SceneUtil::Material, osg::StateAttribute::ON);

            osgUtil::UpdateVisitor update;
            for (std::uint32_t frame = 1; frame <= 6; ++frame)
            {
                if (frame == 4)
                    shape->setStateSet(replaced);

                controller->mShown = frame - 1;
                update.setTraversalNumber(frame);
                enchanted->accept(update);

                mScene.clearPlacement();
                walk(*enchanted, 0, frame);

                ASSERT_EQ(mScene.placements().getRows().size(), 1u) << "on frame " << frame;
                const Rtx::Material& worn
                    = mScene.materials()
                          .getRows()[mScene.placements().getRows()[PlacementIndex(0)].mInstance.mMaterial];
                EXPECT_EQ(pathOf(mScene.textures().getRows()[worn.mDiffuse]),
                    VFS::Path::NormalizedView(frame < 4 ? "textures/w_sword.dds" : "textures/w_axe.dds"))
                    << "on frame " << frame;
                ASSERT_NE(worn.mEnvironment, Rtx::sNoRow) << "on frame " << frame;
                EXPECT_EQ(pathOf(mScene.textures().getRows()[worn.mEnvironment]),
                    "textures/magicitem/caust" + std::to_string(frame - 1) + ".dds")
                    << "the sheet shown on frame " << frame;
                EXPECT_TRUE(worn.mAnimated) << "on frame " << frame;

                mExtractor.retire();
                mScene.clearArrivals();
            }
        }

        /// **Two glows over one shared shape each show their own sheet.** `SceneUtil::CopyOp` shares a drawable
        /// between a model's clones, and a template node stands under every reference walked from it. The copy a
        /// controller writes is the placement's, so each wears its own root's sheet; one copy per shape would show
        /// whichever root the walk applied last.
        TEST_F(RtxSceneExtractorTest, twoGlowsOverOneSharedShapeEachShowTheirOwnSheet)
        {
            for (const bool onDrawable : { false, true })
            {
                Rtx::SceneIdentities identities;
                Rtx::SceneDesc scene(identities);
                SceneExtractor extractor(scene, mContext, sSubjectExtractorRoom, HoldTier::Shown);

                const osg::ref_ptr<osg::Group> shape = makeShape(shapeState(), onDrawable);
                const std::array<osg::ref_ptr<FlipController>, 2> glows{ makeFlip(), new FlipController };
                glows[1]->mSheets = glows[0]->mSheets;

                osg::ref_ptr<osg::Group> both = new osg::Group;
                for (const osg::ref_ptr<FlipController>& glow : glows)
                {
                    osg::ref_ptr<osg::Group> enchanted = new osg::Group;
                    enchanted->addChild(shape);
                    enchanted->addUpdateCallback(glow);
                    both->addChild(enchanted);
                }

                const char* const where = onDrawable ? " with the state set on the drawable" : "";

                osgUtil::UpdateVisitor update;
                for (std::uint32_t frame = 1; frame <= 4; ++frame)
                {
                    glows[0]->mShown = frame % 32;
                    glows[1]->mShown = (frame + 16) % 32;
                    update.setTraversalNumber(frame);
                    both->accept(update);

                    scene.clearPlacement();
                    extractor.extract(*both, osg::Matrixd::identity(), 0, WalkTold{ .mFrame = frame });

                    const auto placements = scene.placements().getRows();
                    ASSERT_EQ(placements.size(), 2u) << "on frame " << frame << where;
                    for (std::size_t at = 0; at < 2; ++at)
                    {
                        const Rtx::Material& worn
                            = scene.materials().getRows()[placements.items()[at].mInstance.mMaterial];
                        ASSERT_NE(worn.mEnvironment, Rtx::sNoRow) << "on frame " << frame << where;
                        EXPECT_EQ(pathOf(scene.textures().getRows()[worn.mEnvironment]),
                            VFS::Path::Normalized(glows[at]->mSheets[glows[at]->mShown]->getFileName()))
                            << "placement " << at << " on frame " << frame << where;
                    }

                    extractor.retire();
                    scene.clearArrivals();
                }
            }
        }

        /// An actor's fade rides its placement, and a model's own alpha does not ride it twice.
        ///
        /// **`alpha` has two writers.** `MWRender::TransparencyUpdater` writes it beside `actorFade` above the whole
        /// actor (distance fade, Invisibility, Chameleon); `NifOsg::AlphaController` writes it alone, the surface's
        /// own opacity, read into the material and not the placement. The pair tells them apart.
        ///
        /// **On the placement and never on the material**: OpenMW's clone keeps state sets by reference, so every
        /// actor built from one body part reads one material, and a fade there would fade all of them.
        TEST_F(RtxSceneExtractorTest, anActorsFadeRidesItsPlacementAndAModelsOwnAlphaDoesNot)
        {
            Rtx::SceneIdentities identities;
            const auto extractOne = [&identities](float alpha, std::optional<float> actorFade, float opacity) {
                osg::ref_ptr<osg::Group> parent = new osg::Group;
                osg::StateSet& above = *parent->getOrCreateStateSet();
                above.addUniform(new osg::Uniform("alpha", alpha));
                if (actorFade.has_value())
                    above.addUniform(new osg::Uniform("actorFade", *actorFade));

                osg::ref_ptr<osg::Geometry> quad = makeQuad();
                osg::StateSet& own = *quad->getOrCreateStateSet();
                paint(own, "textures/tx_a_imperial_helmet.dds");
                own.setAttributeAndModes(new osg::BlendFunc, osg::StateAttribute::ON);
                parent->addChild(quad);

                Rtx::SceneDesc scene(identities);
                WalkContext context{};
                SceneExtractor extractor(scene, context, sSubjectExtractorRoom, HoldTier::Shown);
                extractor.extract(*parent, osg::Matrixd::identity(), 0);

                EXPECT_EQ(scene.placements().getRows().size(), 1u);
                EXPECT_EQ(scene.materials().getRows().size(), 1u);

                // The material is asked as well, because the fade landing there instead would pass
                // every other assertion in this test.
                EXPECT_EQ(scene.materials().getRows().items().front().mOpacity, opacity)
                    << "a shared material took one actor's fade";

                Rtx::RowVector<Rtx::InstanceRecord, Rtx::PlacementIndex> records;
                Rtx::makeInstanceRecords(scene, records);
                EXPECT_EQ(records.size(), 1u);
                // A fade is not a hole: traversal still stops for the placement, as a cutout where
                // it is whole and as a translucent surface where it is not, and `candidateStops`
                // reads the mask's holes off the material either way. One of the two and not both,
                // because a translucent row is never counted as a cutout (`PlacedTraversal`).
                EXPECT_TRUE(records.items().front().mCutout || records.items().front().mTranslucent)
                    << "a fade let traversal commit the mask's holes";
                EXPECT_NE(records.items().front().mCutout, records.items().front().mTranslucent);

                return scene.placements().getRows().items().front().mInstance.mOpacity;
            };

            // Halves and quarters, so the product is exact in binary and the assertion is the
            // arithmetic rather than a tolerance: this is `objects.frag`'s own `alpha * actorFade`.
            EXPECT_EQ(extractOne(0.5f, 0.25f, 1.0f), 0.125f);
            EXPECT_EQ(extractOne(1.0f, 1.0f, 1.0f), 1.0f) << "an actor nothing is hiding";
            EXPECT_EQ(extractOne(0.5f, std::nullopt, 0.5f), 1.0f)
                << "a model animating its own alpha, counted once and in the material";
        }

        /// A placement keeps its slot while its fade changes, which is the only way a fade arrives. An actor fades
        /// over the last tenth of `actors processing range`, tens of frames in one slot, and a slot is what a hit
        /// reads back, so it cannot be replaced. A record built from the faded slot is translucent, which forces the
        /// candidate loop traversal would otherwise skip.
        TEST_F(RtxSceneExtractorTest, aPlacementKeepsItsSlotWhileItsFadeChanges)
        {
            osg::ref_ptr<osg::Group> parent = new osg::Group;
            osg::StateSet& above = *parent->getOrCreateStateSet();
            osg::ref_ptr<osg::Uniform> fade = new osg::Uniform("actorFade", 1.0f);
            above.addUniform(fade);
            above.addUniform(new osg::Uniform("alpha", 1.0f));
            parent->addChild(makeQuad());

            walk(*parent);

            Rtx::RowVector<Rtx::InstanceRecord, Rtx::PlacementIndex> records;
            ASSERT_EQ(mScene.placements().getRows().size(), 1u);
            EXPECT_EQ(mScene.placements().getRows().items().front().mInstance.mOpacity, 1.0f);
            Rtx::makeInstanceRecords(mScene, records);
            EXPECT_FALSE(records.items().front().mTranslucent) << "an actor at full brightness stops every ray";

            mScene.placements().advance();
            fade->set(0.25f);
            walk(*parent);

            EXPECT_EQ(mScene.placements().getRows().size(), 1u) << "a second placement rather than the one that faded";
            EXPECT_EQ(mScene.placements().getRows().items().front().mInstance.mOpacity, 0.25f);

            // A fade is a row to rewrite — what traversal is told changed — and not a move: the
            // record carries no motion, or the actor would smear across the frame it faded on.
            ASSERT_EQ(mScene.placements().getMoved().size(), 1u)
                << "a placement that faded on the spot reported no row to write";
            EXPECT_EQ(mScene.placements().getMoved().front(), PlacementIndex(0));

            Rtx::makeInstanceRecords(mScene, records);
            EXPECT_TRUE(records.items().front().mTranslucent);
            EXPECT_EQ(records.items().front().mMotion, Rtx::toTransform3x4(osg::Matrixf::identity()))
                << "a fade on the spot carried a motion";
        }

        /// The emissive multiplier is folded into the colour, because their product is all the game's shader
        /// uses, and *past* the decode, because a multiplier is a gain on the light and not a colour.
        ///
        /// The content states `(0.5, 0.25, 0)` as authored; the sRGB curve takes it to `(0.2140411, 0.0508761, 0)`,
        /// within a millionth because the curve is a `pow`.
        TEST_F(RtxSceneExtractorTest, anEmissiveMultiplierIsFoldedIntoTheColourItScales)
        {
            Rtx::SceneIdentities identities;
            const auto extractOne = [&identities](float multiplier) {
                osg::ref_ptr<osg::Geometry> quad = makeQuad();
                osg::StateSet& state = *quad->getOrCreateStateSet();

                SceneUtil::Material& surface = colours(state);
                surface.setEmission(osg::Vec4f(0.5f, 0.25f, 0.0f, 1.0f));
                surface.setEmissiveMultiplier(multiplier);

                Rtx::SceneDesc scene(identities);
                WalkContext context{};
                SceneExtractor extractor(scene, context, sSubjectExtractorRoom, HoldTier::Shown);
                extractor.extract(*quad, osg::Matrixd::identity(), 0);

                EXPECT_EQ(scene.materials().getRows().size(), 1u);
                return scene.materials().getRows().items().front().mEmissiveColour;
            };

            const auto expectScaled = [&](float multiplier) {
                const osg::Vec3f got = extractOne(multiplier);
                EXPECT_NEAR(got.x(), 0.2140411f * multiplier, 1e-6f) << "at " << multiplier;
                EXPECT_NEAR(got.y(), 0.0508761f * multiplier, 1e-6f) << "at " << multiplier;
                EXPECT_EQ(got.z(), 0.0f) << "at " << multiplier;
            };

            expectScaled(2.0f);
            expectScaled(0.5f);

            // The default is one, so a model that asked for nothing keeps the colour it authored.
            expectScaled(1.0f);
        }

        /// A glowing surface earns no lamp; a `LightSource` beside it does the lighting. **Morrowind lights what it
        /// means to light with a `LIGH` record**: a glow is a texture (`EMISSIVE_INTENSITY` says what it is worth
        /// and why no lamp). The record's lamp still derives its two sizes from the stated radius: a flame a
        /// sixteenth of it, the fitting around that flame a quarter.
        TEST_F(RtxSceneExtractorTest, aGlowingSurfaceEarnsNoLampAndARecordDoesTheLighting)
        {
            Rtx::SceneIdentities identities;
            const auto lampsOf = [&identities](bool torch) {
                osg::ref_ptr<osg::MatrixTransform> root = new osg::MatrixTransform(
                    osg::Matrixf::scale(2.0f, 2.0f, 2.0f) * osg::Matrixf::translate(0.0f, 0.0f, 5.0f));

                osg::ref_ptr<osg::Geometry> quad = makeQuad();
                colours(*quad->getOrCreateStateSet()).setEmission(osg::Vec4f(0.5f, 0.25f, 0.0f, 1.0f));
                root->addChild(quad);
                if (torch)
                    root->addChild(makeLightSource(100.0f, osg::Vec4f(1.0f, 1.0f, 1.0f, 1.0f)));

                Rtx::SceneDesc scene(identities);
                WalkContext context{};
                SceneExtractor extractor(scene, context, sSubjectExtractorRoom, HoldTier::Shown);
                extractor.extract(*root, osg::Matrixd::identity(), 0);

                const std::span<const Light> lights = scene.lights();
                return std::vector<Light>(lights.begin(), lights.end());
            };

            EXPECT_TRUE(lampsOf(false).empty()) << "a glow on its own lights nothing";

            const std::vector<Light> lit = lampsOf(true);
            ASSERT_EQ(lit.size(), 1u) << "the record's own lamp and nothing beside it";
            EXPECT_EQ(lit.front().mSourceRadius, 100.0f / 16.0f) << "a record's flame is a sixteenth of its radius";
            EXPECT_EQ(lit.front().mClearance, 0.0f) << "and nothing around it kept clear";
        }

        /// Two-sidedness is the `GL_CULL_FACE` mode the content turned off, and one face otherwise. **Off and never
        /// on.** The scene root turns culling on globally, so a state set that says nothing shows one face; only a
        /// `NiStencilProperty` drawing both faces, or a material file's flag, turns it off.
        TEST_F(RtxSceneExtractorTest, aSurfaceIsTwoSidedWhenTheContentSaidSo)
        {
            Rtx::SceneIdentities identities;
            const auto extractOne = [&identities](bool twoSided) {
                osg::ref_ptr<osg::Geometry> quad = makeQuad();
                colours(*quad->getOrCreateStateSet());
                if (twoSided)
                    quad->getOrCreateStateSet()->setMode(GL_CULL_FACE, osg::StateAttribute::OFF);

                Rtx::SceneDesc scene(identities);
                WalkContext context{};
                SceneExtractor extractor(scene, context, sSubjectExtractorRoom, HoldTier::Shown);
                extractor.extract(*quad, osg::Matrixd::identity(), 0);

                EXPECT_EQ(scene.materials().getRows().size(), 1u);
                return scene.materials().getRows()[MaterialIndex(0)].mTwoSided;
            };

            EXPECT_TRUE(extractOne(true));
            EXPECT_FALSE(extractOne(false));
        }

        /// A card the content doubled for its back reaches the scene as one copy, marked a sheet. Eight vertices
        /// and four triangles, as a leaf is spelled in the files: the back has vertices of its own, so the pair is
        /// found by position, not index. `ShapeFold` says why the copy goes; this says the extractor asks it.
        TEST_F(RtxSceneExtractorTest, aCardDoubledForItsBackIsFoldedToOneCopyAndMarkedASheet)
        {
            Rtx::SceneIdentities identities;
            osg::ref_ptr<osg::Geometry> card = new osg::Geometry;
            card->setVertexArray(makePositions({
                osg::Vec3f(0.0f, 0.0f, 0.0f),
                osg::Vec3f(1.0f, 0.0f, 0.0f),
                osg::Vec3f(1.0f, 1.0f, 0.0f),
                osg::Vec3f(0.0f, 1.0f, 0.0f),
                osg::Vec3f(0.0f, 0.0f, 0.0f),
                osg::Vec3f(1.0f, 0.0f, 0.0f),
                osg::Vec3f(1.0f, 1.0f, 0.0f),
                osg::Vec3f(0.0f, 1.0f, 0.0f),
            }));
            card->addPrimitiveSet(makeTriangles({ 0, 1, 2, 0, 2, 3, 6, 5, 4, 7, 6, 4 }));
            colours(*card->getOrCreateStateSet());

            walk(*card);

            ASSERT_EQ(mScene.meshes().getRows().size(), 1u);
            EXPECT_TRUE(mScene.meshes().getRows()[MeshIndex(0)].mShape.mSheet);
            EXPECT_EQ(mScene.meshes().getRows()[MeshIndex(0)].getTriangleCount(), 2u) << "the back is gone";
            EXPECT_EQ(mScene.meshes().getRows()[MeshIndex(0)].mVertices.mCount, 8u)
                << "its vertices stay; nothing points at them";

            // A plain quad is a quad: nothing paired, nothing dropped, not a sheet.
            osg::ref_ptr<osg::Geometry> quad = makeQuad();
            colours(*quad->getOrCreateStateSet());

            Rtx::SceneDesc plain(identities);
            SceneExtractor other(plain, mContext, sSubjectExtractorRoom, HoldTier::Shown);
            other.extract(*quad, osg::Matrixd::identity(), 0);
            EXPECT_FALSE(plain.meshes().getRows()[MeshIndex(0)].mShape.mSheet);
            EXPECT_EQ(plain.meshes().getRows()[MeshIndex(0)].getTriangleCount(), 2u);
        }

        TEST_F(RtxSceneExtractorTest, aDrawableTheCallerCallsWaterIsShadedAsWaterAndTheRestAreNot)
        {
            Rtx::SceneIdentities identities;
            constexpr osg::Node::NodeMask sWater = 1u << 6;
            constexpr osg::Node::NodeMask sOther = 1u << 3;

            const auto quadWith = [&](osg::Node::NodeMask mask) {
                osg::ref_ptr<osg::Geometry> quad = makeQuad();
                quad->setNodeMask(mask);

                // A state set of its own, because a material is keyed on one and two quads sharing
                // one would be one material between them.
                paint(*quad->getOrCreateStateSet(), "textures/water/water00.dds");

                return quad;
            };

            osg::ref_ptr<osg::Group> root = new osg::Group;
            root->addChild(quadWith(sWater));
            root->addChild(quadWith(sOther));

            // **A drawable that never set a mask, which is nearly every one.** OSG defaults a node mask to all ones,
            // so asking whether the water's bit is *among* a drawable's bits says yes to all of them; what names the
            // water is that no other pass may see it.
            root->addChild(quadWith(~osg::Node::NodeMask{ 0 }));

            // Nothing said, so nothing is water — which is the harness, and every caller that places
            // an analytic sea of its own instead.
            {
                Rtx::SceneDesc scene(identities);
                SceneExtractor silent(scene, mContext, sSubjectExtractorRoom, HoldTier::Shown);
                silent.extract(*root, osg::Matrixd::identity(), 0);

                ASSERT_EQ(scene.materials().getRows().size(), 3u);
                for (const Rtx::Material& material : scene.materials().getRows())
                    EXPECT_EQ(material.mKind, Rtx::MaterialKind::Surface);
            }

            mExtractor.setWaterMask(sWater);
            walk(*root);

            ASSERT_EQ(mScene.materials().getRows().size(), 3u);
            EXPECT_EQ(mScene.materials().getRows()[MaterialIndex(0)].mKind, Rtx::MaterialKind::Water);
            EXPECT_EQ(mScene.materials().getRows()[MaterialIndex(1)].mKind, Rtx::MaterialKind::Surface)
                << "a mask the caller did not name made a surface into a sea";
            EXPECT_EQ(mScene.materials().getRows()[MaterialIndex(2)].mKind, Rtx::MaterialKind::Surface)
                << "a drawable with the default mask was called water, which is every drawable";

            // **What being water is actually for.** A shadow ray has to pass through the surface, or
            // every shallow in the game is lit as though the sea were a wall; the mask is where the
            // record says so, and the material kind is where it comes from.
            Rtx::RowVector<Rtx::InstanceRecord, Rtx::PlacementIndex> records;
            Rtx::makeInstanceRecords(mScene, records);

            ASSERT_EQ(records.size(), 3u);
            EXPECT_EQ(records[PlacementIndex(0)].mMask, Rtx::Shaders::MASK_WATER);
            EXPECT_EQ(records[PlacementIndex(1)].mMask, Rtx::Shaders::MASK_STATIC);
            EXPECT_EQ(records[PlacementIndex(2)].mMask, Rtx::Shaders::MASK_STATIC);
            EXPECT_NE(records[PlacementIndex(0)].mMask, records[PlacementIndex(1)].mMask);
        }

        /// A controller of the shape `NifOsg` builds out of a `NiUVController`: it moves the texture
        /// matrix every time it is applied, and keeps everything else the state set already says.
        class ScrollController : public SceneUtil::StateSetUpdater
        {
        public:
            void setDefaults(osg::StateSet* stateset) override
            {
                SceneUtil::setupTexMatForStateSet(*stateset, 0, osg::Matrixf{});
            }

            void apply(osg::StateSet* stateset, osg::NodeVisitor*) override
            {
                mOffset += 0.01f;
                SceneUtil::setupTexMatForStateSet(*stateset, 0, osg::Matrixf::translate(mOffset, 0.0f, 0.0f));
            }

        private:
            float mOffset = 0.0f;
        };

        /// A hundred crates wear one material.
        ///
        /// One drawable under two transforms is the shape `SceneUtil::CopyOp` makes of a model
        /// placed twice: nodes copied, the drawable and its state set shared. Both placements
        /// resolve to one material.
        TEST_F(RtxSceneExtractorTest, aCopyOfADrawableWearsTheSameMaterial)
        {
            osg::ref_ptr<osg::Geometry> quad = makeQuad();
            osg::StateSet& state = *quad->getOrCreateStateSet();
            paint(state, "textures/tx_leaves.dds");
            state.setAttributeAndModes(new osg::BlendFunc, osg::StateAttribute::ON);

            osg::ref_ptr<osg::Group> root = new osg::Group;
            for (const float x : { 0.0f, 10.0f })
            {
                osg::ref_ptr<osg::MatrixTransform> placed
                    = new osg::MatrixTransform(osg::Matrix::translate(x, 0.0, 0.0));
                placed->addChild(quad);
                root->addChild(placed);
            }

            const ExtractionStats stats = walk(*root);

            ASSERT_EQ(mScene.meshes().getRows().size(), 1u);
            ASSERT_EQ(mScene.materials().getRows().size(), 1u);
            EXPECT_FALSE(mScene.materials().getRows()[MaterialIndex(0)].mAnimated);
            EXPECT_TRUE(mScene.materials().getRows()[MaterialIndex(0)].isCutout());
            EXPECT_EQ(stats.mInstances, 2u);
            ASSERT_EQ(mScene.placements().getRows().size(), 2u);
            EXPECT_EQ(mScene.placements().getRows()[PlacementIndex(0)].mInstance.mMaterial, MaterialIndex(0));
            EXPECT_EQ(mScene.placements().getRows()[PlacementIndex(1)].mInstance.mMaterial, MaterialIndex(0));
        }

        /// A cutout under a controller is an animated material, so every placement of it reaches
        /// the cutout test.
        TEST_F(RtxSceneExtractorTest, aCutoutUnderAControllerIsAnimated)
        {
            osg::ref_ptr<osg::Group> node = new osg::Group;
            node->addChild(makeQuad());
            node->addUpdateCallback(new ScrollController);

            osg::StateSet& state = *node->getOrCreateStateSet();
            paint(state, "textures/tx_banner.dds");
            state.setAttributeAndModes(new osg::BlendFunc, osg::StateAttribute::ON);

            osgUtil::UpdateVisitor update;
            update.setTraversalNumber(1);
            node->accept(update);

            walk(*node, 0, 1);

            ASSERT_EQ(mScene.materials().getRows().size(), 1u);
            EXPECT_TRUE(mScene.materials().getRows()[MaterialIndex(0)].mAnimated);
            EXPECT_TRUE(mScene.materials().getRows()[MaterialIndex(0)].isCutout());
            ASSERT_EQ(mScene.meshes().getRows().size(), 1u);

            // And it stays animated on the frame after, when the material is read again: the flag
            // is a fact about the state set and not about what the controller wrote this time.
            update.setTraversalNumber(2);
            node->accept(update);
            mScene.clearPlacement();
            walk(*node, 0, 2);
            EXPECT_TRUE(mScene.materials().getRows()[MaterialIndex(0)].mAnimated);
        }

        /// A placement wears the material of its own chain, whatever its mesh wore elsewhere.
        ///
        /// **The case the loader cannot produce, built by hand**: one drawable with no state set
        /// of its own, under two parents describing two surfaces. One mesh, two materials, and each
        /// placement wears its parent's.
        TEST_F(RtxSceneExtractorTest, aPlacementWearsTheMaterialOfItsOwnChain)
        {
            osg::ref_ptr<osg::Geometry> quad = makeQuad();

            osg::ref_ptr<osg::Group> root = new osg::Group;
            for (const char* const file : { "textures/tx_first.dds", "textures/tx_second.dds" })
            {
                osg::ref_ptr<osg::Group> parent = new osg::Group;
                paint(*parent->getOrCreateStateSet(), file);
                parent->addChild(quad);
                root->addChild(parent);
            }

            const ExtractionStats stats = walk(*root);

            ASSERT_EQ(mScene.meshes().getRows().size(), 1u);
            ASSERT_EQ(mScene.materials().getRows().size(), 2u);
            EXPECT_EQ(stats.mInstances, 2u);
            ASSERT_EQ(mScene.placements().getRows().size(), 2u);
            EXPECT_EQ(mScene.placements().getRows()[PlacementIndex(0)].mInstance.mMaterial, MaterialIndex(0));
            EXPECT_EQ(mScene.placements().getRows()[PlacementIndex(1)].mInstance.mMaterial, MaterialIndex(1));
        }

        /// **One shared state set under two parents that name two textures is two materials** (`ChainKeys`).
        /// NifOsg puts a `NiNode`'s texturing on its own state set and `SharedStateManager` makes equal state sets
        /// one object across files: one quad whose state set turns culling off under two parents, each painting its
        /// own texture. Keyed on the quad's state set alone the first chain met would decide both; walked again,
        /// the same two materials resolve, so nothing arrives twice.
        TEST_F(RtxSceneExtractorTest, aSharedStateSetUnderTwoParentsWearsEachParentsTexture)
        {
            osg::ref_ptr<osg::Geometry> quad = makeQuad();
            quad->getOrCreateStateSet()->setMode(GL_CULL_FACE, osg::StateAttribute::OFF);

            osg::ref_ptr<osg::Group> root = new osg::Group;
            std::vector<osg::ref_ptr<const osg::StateSet>> painted;
            for (const char* const file : { "textures/tx_first.dds", "textures/tx_second.dds" })
            {
                osg::ref_ptr<osg::Group> parent = new osg::Group;
                paint(*parent->getOrCreateStateSet(), file);
                painted.emplace_back(parent->getStateSet());
                parent->addChild(quad);
                root->addChild(parent);
            }

            walk(*root, 0, 1);

            const auto materials = mScene.materials().getRows();
            const auto textures = mScene.textures().getRows();
            ASSERT_EQ(materials.size(), 2u);
            ASSERT_EQ(textures.size(), 2u);
            const auto placements = mScene.placements().getRows();
            ASSERT_EQ(placements.size(), 2u);
            for (const PlacementIndex at : everyRow<PlacementIndex>(2))
            {
                const Material& worn = materials[placements[at].mInstance.mMaterial];
                EXPECT_TRUE(worn.mTwoSided) << "the quad's own state set is in force at " << at.at();
                ASSERT_NE(worn.mDiffuse, sNoRow);
                EXPECT_EQ(pathOf(textures[worn.mDiffuse]),
                    VFS::Path::NormalizedView(at.at() == 0 ? "textures/tx_first.dds" : "textures/tx_second.dds"))
                    << "placement " << at.at() << " wears its own parent's texture";
            }

            mExtractor.retire();
            mScene.clearPlacement();
            const ExtractionStats again = walk(*root, 0, 2);
            EXPECT_EQ(again.mMaterialsAdded, 0u);
            EXPECT_EQ(again.mMaterialsReused, 2u);
            mExtractor.retire();

            // **And a key goes with the last material under it**: the graph let go of, the walk
            // meets nothing, and nothing but this test holds the parents' state sets, which the
            // pairs of the two chains held.
            root = nullptr;
            const osg::ref_ptr<osg::Group> empty = new osg::Group;
            mScene.clearPlacement();
            walk(*empty, 0, 3);
            EXPECT_EQ(mExtractor.retire().mMaterials, 2u);
            mExtractor.getReleased().clear();
            for (const osg::ref_ptr<const osg::StateSet>& parent : painted)
                EXPECT_EQ(parent->referenceCount(), 1) << "a key outlived its material";
        }

        /// A material a controller rewrites resolves its texture out of the image, not its name.
        ///
        /// **Every frame it is met, because that is what an animated material costs.** Asking by path built a
        /// `VFS::Path::Normalized` off the heap each time, and Morrowind scrolls 432 surfaces in one Vivec cell.
        /// Three walks, because the entry has to survive a sweep: the second is where a cache answers, the third
        /// where a sweep that took the entry would show.
        TEST_F(RtxSceneExtractorTest, anAnimatedMaterialFindsOneTextureSlotEveryFrame)
        {
            osg::ref_ptr<osg::Image> banner = new osg::Image;
            banner->setFileName("textures/tx_banner.dds");

            osg::ref_ptr<ColourController> controller = new ColourController;
            controller->mDiffuse = banner;

            osg::ref_ptr<osg::Geometry> quad = makeQuad();
            osg::ref_ptr<osg::Group> node = new osg::Group;
            node->addChild(quad);
            node->addUpdateCallback(controller);

            osgUtil::UpdateVisitor update;
            for (std::uint32_t frame = 1; frame <= 3; ++frame)
            {
                update.setTraversalNumber(frame);
                node->accept(update);

                mScene.clearPlacement();

                const std::size_t spent = Testing::allocationsIn([&] { walk(*node, 0, frame); });

                // **What the first frame legitimately spends, and every frame after it must not.**
                // The first walk builds the scene: the tables, the identity entries and the one
                // string this texture's path is ever read from. A steady frame reads the same graph
                // and must reach the heap not at all.
                if (frame > 1)
                {
                    EXPECT_EQ(spent, 0u) << spent << " allocations on frame " << frame;
                }

                ASSERT_EQ(mScene.materials().getRows().size(), 1u) << "on frame " << frame;
                EXPECT_TRUE(mScene.materials().getRows()[MaterialIndex(0)].mAnimated);
                EXPECT_EQ(mScene.materials().getRows()[MaterialIndex(0)].mDiffuse, TextureIndex(0))
                    << "the same slot, on frame " << frame;
                EXPECT_EQ(mScene.textures().getRows().size(), 1u) << "a second slot arrived on frame " << frame;

                mExtractor.retire();
            }

            // **And the slot goes when the surface does.** The walk holds a reference of its own so
            // that a slot it names cannot be handed out under it, and a hold nothing gives back is a
            // texture the scene keeps for the rest of the run.
            node->removeChild(quad);
            mScene.clearPlacement();
            walk(*node, 0, 4);
            mExtractor.retire();

            EXPECT_FALSE(mScene.textures().isLive(TextureIndex(0))) << "the walk's own hold outlived the surface";
        }

        /// **A texture a full table refused is not asked again until the table makes room.** An animated
        /// material asks for its images every frame, and each refusal built the image's path off the heap.
        ///
        /// Three walks against the full table, one beside a clamped surface, then one after a file comes to rest:
        /// the second and third catch a refusal asked again, the fifth a remembered refusal outliving the room it
        /// lacked.
        ///
        /// **The refusal is the wrap's and not the file's.** Slot 5 holds the banner clamped, as a colour (a
        /// diffuse with no specular map), so a clamped surface wearing the image the animated one was refused
        /// under a repeat still finds it.
        TEST_F(RtxSceneExtractorTest, aRefusedTextureIsAskedAgainOnlyOnceTheTableMakesRoom)
        {
            TextureTable& textures = mScene.textures();
            Testing::SceneHolds holds(mScene);
            constexpr std::uint32_t clampedSlot = 5;
            for (std::size_t at = 0; at < TextureTable::sCapacity; ++at)
            {
                const TextureIndex slot = at == clampedSlot
                    ? textures.add(VFS::Path::NormalizedView("textures/tx_banner.dds"), TextureWrap::Clamp,
                          TextureEncoding::Colour)
                    : textures.add(VFS::Path::Normalized("textures/tx_" + std::to_string(at) + ".dds"));
                ASSERT_EQ(slot.at(), at);
                holds.texture(slot);
            }

            osg::ref_ptr<osg::Image> banner = new osg::Image;
            banner->setFileName("textures/tx_banner.dds");

            osg::ref_ptr<ColourController> controller = new ColourController;
            controller->mDiffuse = banner;

            osg::ref_ptr<osg::Group> node = new osg::Group;
            node->addChild(makeQuad());
            node->addUpdateCallback(controller);

            osg::ref_ptr<osg::Texture2D> clamp = new osg::Texture2D(banner);
            clamp->setWrap(osg::Texture::WRAP_S, osg::Texture::CLAMP_TO_EDGE);
            clamp->setWrap(osg::Texture::WRAP_T, osg::Texture::CLAMP_TO_EDGE);
            osg::ref_ptr<osg::Geometry> clamped = makeQuad();
            clamped->getOrCreateStateSet()->setTextureAttributeAndModes(0, clamp, osg::StateAttribute::ON);
            clamped->getOrCreateStateSet()->setTextureAttribute(0,
                new SceneUtil::TextureType(std::string(sTextureRoleNames.name(TextureRole::Diffuse))),
                osg::StateAttribute::ON);

            // Under one parent from the first frame, so the animated surface is one placement
            // throughout and the clamped one joins it beside.
            osg::ref_ptr<osg::Group> both = new osg::Group;
            both->addChild(node);

            osgUtil::UpdateVisitor update;
            for (std::uint32_t frame = 1; frame <= 3; ++frame)
            {
                update.setTraversalNumber(frame);
                both->accept(update);
                mScene.clearPlacement();

                const std::size_t spent = Testing::allocationsIn([&] { walk(*both, 0, frame); });

                if (frame > 1)
                {
                    EXPECT_EQ(spent, 0u) << spent << " allocations on frame " << frame;
                }

                EXPECT_EQ(textures.getRefused(), 1u) << "asked again on frame " << frame;
                ASSERT_EQ(mScene.materials().getRows().size(), 1u);
                EXPECT_EQ(mScene.materials().getRows()[MaterialIndex(0)].mDiffuse, sNoRow);

                mExtractor.retire();
            }

            both->addChild(clamped);

            update.setTraversalNumber(4);
            both->accept(update);
            mScene.clearPlacement();
            walk(*both, 0, 4);
            mExtractor.retire();

            EXPECT_EQ(textures.getRefused(), 1u);
            ASSERT_EQ(mScene.materials().getRows().size(), 2u);
            EXPECT_EQ(mScene.materials().getRows()[MaterialIndex(0)].mDiffuse, sNoRow);
            EXPECT_EQ(mScene.materials().getRows()[MaterialIndex(1)].mDiffuse, TextureIndex(clampedSlot))
                << "refused for another wrap's want";

            // **A file the device stands rests, and frees no slot**: the room it leaves is what wakes the refused
            // take (`TextureTable::getRoomMade`), and the take frees it.
            textures.setStanding(TextureIndex(9), true);
            holds.dropTexture(TextureIndex(9));
            EXPECT_EQ(textures.getResting().getCount(), 1u);

            update.setTraversalNumber(5);
            both->accept(update);
            mScene.clearPlacement();
            walk(*both, 0, 5);

            EXPECT_EQ(textures.getRefused(), 1u);
            EXPECT_EQ(textures.getResting().getCount(), 0u);
            ASSERT_EQ(mScene.materials().getRows().size(), 2u);
            EXPECT_EQ(mScene.materials().getRows()[MaterialIndex(0)].mDiffuse, TextureIndex(9))
                << "the rested slot is the refused texture's";
        }

        /// **A material over an image that stands names it without a string.** The image is taken by its path,
        /// normalised into a scratch the thread keeps; a `VFS::Path::Normalized` apiece was a string per material
        /// (past the short string's room, as every texture's path is). Measured where nothing else of an arrival
        /// reaches the heap: a material that came and went before leaves the room the third takes over.
        TEST_F(RtxSceneExtractorTest, aMaterialOverAStandingImageAllocatesNoPath)
        {
            osg::ref_ptr<osg::Image> image = new osg::Image;
            image->setFileName("textures/tx_a_path_past_the_short_string.dds");
            const auto paintedQuad = [&](osg::StateAttribute::GLModeValue culled) {
                osg::ref_ptr<osg::Geometry> quad = makeQuad();
                paint(*quad->getOrCreateStateSet(), *image);
                quad->getStateSet()->setMode(GL_CULL_FACE, culled);
                return quad;
            };

            osg::ref_ptr<osg::Group> root = new osg::Group;
            root->addChild(paintedQuad(osg::StateAttribute::ON));
            const auto frame = [&](std::size_t number) {
                mScene.clearPlacement();
                const std::size_t spent = Testing::allocationsIn([&] { walk(*root, 0, number); });
                mExtractor.retire();
                mExtractor.getReleased().clear();
                return spent;
            };
            frame(1);

            const osg::ref_ptr<osg::Geometry> passing = paintedQuad(osg::StateAttribute::OFF);
            root->addChild(passing);
            frame(2);
            root->removeChild(passing);
            frame(3);

            root->addChild(paintedQuad(osg::StateAttribute::OFF));
            const std::size_t spent = frame(4);
            EXPECT_EQ(mScene.materials().getLiveCount(), 2u);
            EXPECT_EQ(spent, 0u) << spent << " allocations for a material over a standing image";
        }

        /// The surface is read from its controller every frame, and from whichever controller the node carries now.
        ///
        /// **Which controller a node hangs off is a fact about this frame and not about the entry.** Content may add
        /// or remove one, and holding the controller beside the held state set would keep animating a surface by one
        /// the graph no longer has. Three different reds, so each walk has one answer and no other.
        TEST_F(RtxSceneExtractorTest, aSurfaceIsReadEachFrameAndFollowsAControllerSwappedUnderTheWalk)
        {
            osg::ref_ptr<ColourController> first = new ColourController;
            first->mRed = 0.25f;

            osg::ref_ptr<osg::Group> node = new osg::Group;
            node->addChild(makeQuad());
            node->addUpdateCallback(first);

            walk(*node, 0, 1);

            ASSERT_EQ(mScene.materials().getRows().size(), 1u);
            expectRed(mScene.materials().getRows()[MaterialIndex(0)].mDiffuseColour, 0.0508761f);

            // What the entry holds is the state set and never what was written into it, so a second
            // walk reads the surface again.
            first->mRed = 0.5f;
            mScene.clearPlacement();
            walk(*node, 0, 2);

            ASSERT_EQ(mScene.materials().getRows().size(), 1u) << "the same surface is the same slot";
            expectRed(mScene.materials().getRows()[MaterialIndex(0)].mDiffuseColour, 0.2140411f);

            // And the chain changes under it: the controller swapped under the walk is not the one
            // that painted the surface.
            osg::ref_ptr<ColourController> second = new ColourController;
            second->mRed = 0.75f;
            node->removeUpdateCallback(first);
            node->addUpdateCallback(second);

            mScene.clearPlacement();
            walk(*node, 0, 3);

            ASSERT_EQ(mScene.materials().getRows().size(), 1u);
            expectRed(mScene.materials().getRows()[MaterialIndex(0)].mDiffuseColour, 0.5225216f);

            // **A controller moved from one chain to the other is a chain changed**, though the
            // same callbacks stand in the same order read cull first: a cull chain `first→second`
            // applies `second` last, and `second` on the update chain beside `first` on the cull
            // chain applies `first` last, as the rasterizer runs them.
            first->mRed = 0.25f;
            node->removeUpdateCallback(second);
            node->addCullCallback(first);
            node->addCullCallback(second);
            mScene.clearPlacement();
            walk(*node, 0, 4);
            ASSERT_EQ(mScene.materials().getRows().size(), 1u);
            expectRed(mScene.materials().getRows()[MaterialIndex(0)].mDiffuseColour, 0.5225216f);

            node->removeCullCallback(second);
            node->addUpdateCallback(second);
            mScene.clearPlacement();
            walk(*node, 0, 5);
            ASSERT_EQ(mScene.materials().getRows().size(), 1u);
            expectRed(mScene.materials().getRows()[MaterialIndex(0)].mDiffuseColour, 0.0508761f);

            // **A controller the game frees, and the next one made where it stood.** The entry
            // holds what it found, so the freed one's address is not the next one's while the entry
            // could take the new for the old, and lets it go once a walk finds the chains changed.
            const osg::observer_ptr<ColourController> freed = first.get();
            node->removeCullCallback(first);
            first = nullptr;
            EXPECT_TRUE(freed.valid()) << "a controller the walk found was freed under its entry";

            osg::ref_ptr<ColourController> third = new ColourController;
            third->mRed = 0.5f;
            node->addCullCallback(third);
            mScene.clearPlacement();
            walk(*node, 0, 6);
            ASSERT_EQ(mScene.materials().getRows().size(), 1u);
            expectRed(mScene.materials().getRows()[MaterialIndex(0)].mDiffuseColour, 0.2140411f);
            EXPECT_FALSE(freed.valid()) << "the entry kept a controller the chains no longer hold";
        }
    }
}
