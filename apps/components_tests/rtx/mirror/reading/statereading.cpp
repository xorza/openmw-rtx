#include <array>
#include <cstdint>
#include <utility>

#include <gtest/gtest.h>

#include <osg/AlphaFunc>
#include <osg/BlendFunc>
#include <osg/CopyOp>
#include <osg/CullFace>
#include <osg/Depth>
#include <osg/Fog>
#include <osg/FrontFace>
#include <osg/GL>
#include <osg/Image>
#include <osg/Matrixf>
#include <osg/PolygonOffset>
#include <osg/StateAttribute>
#include <osg/StateSet>
#include <osg/Stencil>
#include <osg/Texture2D>
#include <osg/Uniform>
#include <osg/Vec2f>
#include <osg/Vec3f>
#include <osg/Vec4f>
#include <osg/ref_ptr>

#include <apps/components_tests/rtx/support/allocations.hpp>
#include <components/rtx/image/colour.hpp>
#include <components/rtx/image/specularlayout.hpp>
#include <components/rtx/image/textureencoding.hpp>
#include <components/rtx/image/texturewrap.hpp>
#include <components/rtx/mirror/reading/statereading.hpp>
#include <components/rtx/mirror/reading/surfacedescription.hpp>
#include <components/rtx/scene/surface.hpp>
#include <components/sceneutil/material.hpp>
#include <components/sceneutil/texmat.hpp>
#include <components/sceneutil/texturetype.hpp>
#include <components/shader/removedalphafunc.hpp>

namespace Rtx
{
    namespace
    {
        /// Every role is spelled as the loader binds it, which the content decides and a renamed role
        /// would stop reading; `blendMap` is bound the same way and is not a role.
        TEST(RtxStateReadingTest, everyRoleIsSpelledAsTheLoaderBindsIt)
        {
            constexpr std::array bound{
                std::pair{ TextureRole::Diffuse, "diffuseMap" },
                std::pair{ TextureRole::Normal, "normalMap" },
                std::pair{ TextureRole::NormalHeight, "normalHeightMap" },
                std::pair{ TextureRole::Emissive, "emissiveMap" },
                std::pair{ TextureRole::Specular, "specularMap" },
                std::pair{ TextureRole::Dark, "darkMap" },
                std::pair{ TextureRole::Detail, "detailMap" },
                std::pair{ TextureRole::Decal, "decalMap" },
                std::pair{ TextureRole::Gloss, "glossMap" },
                std::pair{ TextureRole::Bump, "bumpMap" },
                std::pair{ TextureRole::Environment, "envMap" },
            };
            ASSERT_EQ(bound.size(), sTextureRoleNames.mNames.size()) << "a role this test does not pin";
            for (const auto& [role, spelling] : bound)
                EXPECT_EQ(sTextureRoleNames.name(role), spelling);

            EXPECT_FALSE(sTextureRoleNames.named("blendMap").has_value());
        }

        /// A state set that sets only modes and uniforms describes no surface, and leaves the
        /// material it was folded into as it was.
        TEST(RtxStateReadingTest, aStateSetWithNoMaterialAndNoTextureSaysNothing)
        {
            osg::ref_ptr<osg::StateSet> state = new osg::StateSet;
            state->setMode(GL_CULL_FACE, osg::StateAttribute::OFF);
            state->addUniform(new osg::Uniform("alpha", 0.5f));

            SurfaceDescription material;
            EXPECT_FALSE(describeStateSet(*state, material));

            // What it does say still lands: the walk folds a node that only sets a mode on the way
            // down, and a shape three nodes under it wears the mode.
            EXPECT_TRUE(material.mTwoSided);
            EXPECT_FLOAT_EQ(material.mOpacity, 0.5f);
        }

        /// A texture's role is the `TextureType` beside it or the sampler uniform naming its unit,
        /// and a unit nothing names is not the surface's: the rasterizer's own effects bind one
        /// that way, and a walk must not take the water's ripples for a surface.
        TEST(RtxStateReadingTest, aTextureIsReadByItsTypeOrItsSamplerAndAnUnnamedUnitIsNot)
        {
            osg::ref_ptr<osg::Image> diffuse = new osg::Image;
            osg::ref_ptr<osg::Image> glow = new osg::Image;
            osg::ref_ptr<osg::Image> normal = new osg::Image;
            osg::ref_ptr<osg::Image> blend = new osg::Image;

            osg::ref_ptr<osg::StateSet> unnamed = new osg::StateSet;
            unnamed->setTextureAttributeAndModes(0, new osg::Texture2D(diffuse));

            SurfaceDescription material;
            EXPECT_FALSE(describeStateSet(*unnamed, material));
            EXPECT_EQ(material.getTexture(SurfaceMap::Diffuse), nullptr);

            osg::ref_ptr<osg::StateSet> state = new osg::StateSet;
            state->setTextureAttributeAndModes(0, new osg::Texture2D(diffuse));
            state->setTextureAttribute(0, new SceneUtil::TextureType("diffuseMap"));
            state->setTextureAttributeAndModes(1, new osg::Texture2D(glow));
            state->setTextureAttribute(1, new SceneUtil::TextureType("emissiveMap"));
            state->setTextureAttributeAndModes(2, new osg::Texture2D(normal));
            state->addUniform(new osg::Uniform("normalMap", 2));
            // A blend map is bound the same way and is not what the surface is made of.
            state->setTextureAttributeAndModes(3, new osg::Texture2D(blend));
            state->addUniform(new osg::Uniform("blendMap", 3));

            EXPECT_TRUE(describeStateSet(*state, material));
            EXPECT_EQ(material.getTexture(SurfaceMap::Diffuse), diffuse.get());
            EXPECT_EQ(material.getTexture(SurfaceMap::Emissive), glow.get());
            EXPECT_EQ(material.getTexture(SurfaceMap::Dark), nullptr);
            EXPECT_EQ(material.getTexture(SurfaceMap::Environment), nullptr);
            EXPECT_EQ(material.getTexture(SurfaceMap::Normal), normal.get()) << "named by its sampler";
            EXPECT_FALSE(material.mNormalHeight) << "a normal map bound as one carries no height";
            EXPECT_EQ(material.getTexture(SurfaceMap::Specular), nullptr);

            // **The companion maps are kept under the type `Shader::MapVisitor` gives them**: a
            // normal map with height and one without are one map, and the specular map its own.
            osg::ref_ptr<osg::Image> height = new osg::Image;
            osg::ref_ptr<osg::Image> specular = new osg::Image;
            osg::ref_ptr<osg::StateSet> companions = new osg::StateSet;
            companions->setTextureAttributeAndModes(0, new osg::Texture2D(diffuse));
            companions->setTextureAttribute(0, new SceneUtil::TextureType("diffuseMap"));
            companions->setTextureAttributeAndModes(1, new osg::Texture2D(height));
            companions->setTextureAttribute(1, new SceneUtil::TextureType("normalHeightMap"));
            companions->setTextureAttributeAndModes(2, new osg::Texture2D(specular));
            companions->setTextureAttribute(2, new SceneUtil::TextureType("specularMap"));
            SurfaceDescription kept;
            EXPECT_TRUE(describeStateSet(*companions, kept));
            EXPECT_EQ(kept.getTexture(SurfaceMap::Normal), height.get());
            EXPECT_EQ(kept.getTexture(SurfaceMap::Specular), specular.get());
            EXPECT_TRUE(kept.mNormalHeight) << "a normal map bound with its height";

            // **And a map of two channels has no height to carry**, however it was bound: its alpha
            // reads one, which the rasterizer's visitor turns parallax off for.
            height->setPixelFormat(GL_COMPRESSED_RED_GREEN_RGTC2_EXT);
            SurfaceDescription twoChannels;
            EXPECT_TRUE(describeStateSet(*companions, twoChannels));
            EXPECT_EQ(twoChannels.getTexture(SurfaceMap::Normal), height.get());
            EXPECT_FALSE(twoChannels.mNormalHeight);

            // Every role the content can bind is a map the trace reads, a normal map with its height or without.
            EXPECT_EQ(mapOf(TextureRole::Normal), SurfaceMap::Normal);
            EXPECT_EQ(mapOf(TextureRole::NormalHeight), SurfaceMap::Normal);
            EXPECT_EQ(mapOf(TextureRole::Specular), SurfaceMap::Specular);
            EXPECT_EQ(mapOf(TextureRole::Detail), SurfaceMap::Detail);
            EXPECT_EQ(mapOf(TextureRole::Decal), SurfaceMap::Decal);
            EXPECT_EQ(mapOf(TextureRole::Gloss), SurfaceMap::Gloss);
            EXPECT_EQ(mapOf(TextureRole::Bump), SurfaceMap::Bump);
        }

        /// The colours come off the material attribute, and the opacity off it too until an
        /// `alpha` uniform animates it — unless `actorFade` stands beside that, which is the game
        /// fading an actor and not the surface's own.
        TEST(RtxStateReadingTest, theColoursAreTheMaterialsAndTheOpacityFollowsTheAlphaUniform)
        {
            osg::ref_ptr<SceneUtil::Material> colours = new SceneUtil::Material;
            colours->setDiffuse(osg::Vec4f(0.25f, 0.5f, 0.75f, 0.5f));
            colours->setAmbient(osg::Vec4f(0.1f, 0.2f, 0.3f, 1.0f));
            colours->setEmission(osg::Vec4f(0.5f, 0.25f, 0.0f, 1.0f));
            colours->setSpecular(osg::Vec4f(0.0f, 0.0f, 0.0f, 0.0f));
            colours->setShininess(12.0f);
            colours->setEmissiveMultiplier(2.0f);
            colours->setVertexColorMode(SceneUtil::VertexColorModes::Emission);

            osg::ref_ptr<osg::StateSet> state = new osg::StateSet;
            state->setAttribute(colours);

            SurfaceDescription material;
            EXPECT_TRUE(describeStateSet(*state, material));
            EXPECT_EQ(material.mDiffuseColour, (EncodedColour{ 0.25f, 0.5f, 0.75f }));
            EXPECT_FLOAT_EQ(material.mOpacity, 0.5f);
            EXPECT_EQ(material.mAmbientColour, (EncodedColour{ 0.1f, 0.2f, 0.3f }));
            EXPECT_EQ(material.mEmissiveColour, (EncodedColour{ 0.5f, 0.25f, 0.0f }));
            EXPECT_FLOAT_EQ(material.mEmissiveMult, 2.0f);
            EXPECT_EQ(material.mVertexColour, VertexColour::Glow);

            // Where the vertex colour is the diffuse, its alpha is the opacity, and every vertex
            // alpha reads as one. A vertex ambient leaves the material's diffuse, alpha and all.
            // **And which of the rasterizer's colours each mode replaces**: both under
            // `AmbientAndDiffuse`, one each under `Diffuse` and `Ambient`, the glow under `Emission`,
            // and none under `None` or `Specular`, which nothing here reads.
            struct ModeRead
            {
                SceneUtil::VertexColorModes mMode;
                float mOpacity;
                VertexColour mReplaces;
            };
            constexpr std::array<ModeRead, 6> modes{ {
                { SceneUtil::VertexColorModes::AmbientAndDiffuse, 1.0f, VertexColour::Tint },
                { SceneUtil::VertexColorModes::Diffuse, 1.0f, VertexColour::Diffuse },
                { SceneUtil::VertexColorModes::Ambient, 0.5f, VertexColour::Ambient },
                { SceneUtil::VertexColorModes::Emission, 0.5f, VertexColour::Glow },
                { SceneUtil::VertexColorModes::None, 0.5f, VertexColour::None },
                { SceneUtil::VertexColorModes::Specular, 0.5f, VertexColour::None },
            } };
            for (const ModeRead& read : modes)
            {
                colours->setVertexColorMode(read.mMode);
                SurfaceDescription tinted;
                describeStateSet(*state, tinted);
                EXPECT_FLOAT_EQ(tinted.mOpacity, read.mOpacity) << static_cast<std::int32_t>(read.mMode);
                EXPECT_EQ(tinted.mVertexColour, read.mReplaces) << static_cast<std::int32_t>(read.mMode);
            }
            colours->setVertexColorMode(SceneUtil::VertexColorModes::Emission);

            // What `NifOsg::AlphaController` writes, on a state set of the traversal's own.
            osg::ref_ptr<osg::StateSet> animated = new osg::StateSet(*state, osg::CopyOp::SHALLOW_COPY);
            animated->addUniform(new osg::Uniform("alpha", 0.125f));
            describeStateSet(*animated, material);
            EXPECT_FLOAT_EQ(material.mOpacity, 0.125f);

            // What `MWRender::TransparencyUpdater` writes above a whole actor, which is a fade the
            // walk reads for itself and not a surface's opacity.
            osg::ref_ptr<osg::StateSet> faded = new osg::StateSet;
            faded->addUniform(new osg::Uniform("alpha", 0.75f));
            faded->addUniform(new osg::Uniform("actorFade", 0.5f));
            material.mOpacity = 1.0f;
            EXPECT_FALSE(describeStateSet(*faded, material));
            EXPECT_FLOAT_EQ(material.mOpacity, 1.0f);
        }

        /// A test is a cutout at its reference on the sides its function passes, a blend function
        /// wins over it, and the visitor's rewrite — a `RemovedAlphaFunc` at a default threshold
        /// beside an `alphaRef` uniform — reads the same as the attribute it replaced. `ALWAYS` is
        /// no test, which is what the scene root wears. A test is a cutout wherever it fails some
        /// alpha: `GREATER` at nought cuts the bare texels, and `GEQUAL` at nought cuts nothing.
        TEST(RtxStateReadingTest, alphaTestingAndBlendingReadAsTheLoaderWroteThem)
        {
            osg::ref_ptr<osg::StateSet> tested = new osg::StateSet;
            tested->setAttributeAndModes(new osg::AlphaFunc(osg::AlphaFunc::GREATER, 128.0f / 255.0f));

            SurfaceDescription material;
            describeStateSet(*tested, material);
            EXPECT_EQ(material.mAlphaMode, AlphaMode::Cutout);
            EXPECT_FLOAT_EQ(material.mAlphaTest.mReference, 128.0f / 255.0f);
            EXPECT_EQ(material.mAlphaTest.mPasses, Shaders::ALPHA_PASSES_ABOVE);

            osg::ref_ptr<osg::StateSet> visited = new osg::StateSet;
            visited->setAttribute(Shader::RemovedAlphaFunc::getInstance(osg::AlphaFunc::GREATER),
                osg::StateAttribute::ON | osg::StateAttribute::PROTECTED);
            visited->addUniform(new osg::Uniform("alphaRef", 64.0f / 255.0f));

            material = SurfaceDescription{};
            describeStateSet(*visited, material);
            EXPECT_EQ(material.mAlphaMode, AlphaMode::Cutout);
            EXPECT_FLOAT_EQ(material.mAlphaTest.mReference, 64.0f / 255.0f);
            EXPECT_EQ(material.mAlphaTest.mPasses, Shaders::ALPHA_PASSES_ABOVE);

            // Blending on top of the test: the mode says blend and the threshold survives.
            osg::ref_ptr<osg::StateSet> blended = new osg::StateSet;
            blended->setAttributeAndModes(new osg::BlendFunc);
            describeStateSet(*blended, material);
            EXPECT_EQ(material.mAlphaMode, AlphaMode::Blend);
            EXPECT_FLOAT_EQ(material.mAlphaTest.mReference, 64.0f / 255.0f);

            // And a test folded in after the blend keeps the blend.
            describeStateSet(*tested, material);
            EXPECT_EQ(material.mAlphaMode, AlphaMode::Blend);
            EXPECT_FLOAT_EQ(material.mAlphaTest.mReference, 128.0f / 255.0f);

            // **The mode says whether a surface blends, and the function how.** A function attached with its mode off
            // blends nothing and falls back to the test, and still says how a mode turned on nearer composites; a
            // function alone turns nothing on; and a parent that turned blending off for everything under it, with
            // `OVERRIDE`, keeps it off against a child's function and mode.
            osg::ref_ptr<osg::StateSet> additiveOff = new osg::StateSet;
            additiveOff->setAttributeAndModes(new osg::BlendFunc(GL_SRC_ALPHA, GL_ONE), osg::StateAttribute::OFF);
            describeStateSet(*additiveOff, material);
            EXPECT_EQ(material.mAlphaMode, AlphaMode::Cutout);
            EXPECT_EQ(material.mBlend, BlendKind::Add);
            osg::ref_ptr<osg::StateSet> modeOn = new osg::StateSet;
            modeOn->setMode(GL_BLEND, osg::StateAttribute::ON);
            describeStateSet(*modeOn, material);
            EXPECT_EQ(material.mAlphaMode, AlphaMode::Blend);
            EXPECT_EQ(material.mBlend, BlendKind::Add);

            osg::ref_ptr<osg::StateSet> functionAlone = new osg::StateSet;
            functionAlone->setAttribute(new osg::BlendFunc(GL_ONE, GL_ONE));
            material = SurfaceDescription{};
            describeStateSet(*functionAlone, material);
            EXPECT_EQ(material.mAlphaMode, AlphaMode::Opaque);
            EXPECT_EQ(material.mBlend, BlendKind::AddWhole);

            osg::ref_ptr<osg::StateSet> offForAll = new osg::StateSet;
            offForAll->setAttributeAndModes(
                new osg::BlendFunc, osg::StateAttribute::OFF | osg::StateAttribute::OVERRIDE);
            SurfaceLocks locks;
            material = SurfaceDescription{};
            describeStateSet(*offForAll, material, locks);
            describeStateSet(*blended, material, locks);
            EXPECT_EQ(material.mAlphaMode, AlphaMode::Opaque);

            osg::ref_ptr<osg::StateSet> root = new osg::StateSet;
            root->setAttribute(Shader::RemovedAlphaFunc::getInstance(GL_ALWAYS));
            material = SurfaceDescription{};
            describeStateSet(*root, material);
            EXPECT_EQ(material.mAlphaMode, AlphaMode::Opaque);
            EXPECT_EQ(material.mAlphaTest, AlphaTest{}) << "a test that cuts nothing is no test";

            // Each function as the sides it passes on, and whether it cuts anything at its
            // reference: one row per function a NIF can state.
            // The two that cut nothing at their reference read as no test.
            const struct
            {
                osg::AlphaFunc::ComparisonFunction mFunction = osg::AlphaFunc::NEVER;
                float mReference{};
                AlphaTest mRead;
                AlphaMode mMode{};
            } functions[] = {
                { osg::AlphaFunc::NEVER, 0.5f, { 0.5f, 0u }, AlphaMode::Cutout },
                { osg::AlphaFunc::LESS, 0.5f, { 0.5f, Shaders::ALPHA_PASSES_BELOW }, AlphaMode::Cutout },
                { osg::AlphaFunc::EQUAL, 0.5f, { 0.5f, Shaders::ALPHA_PASSES_AT }, AlphaMode::Cutout },
                { osg::AlphaFunc::LEQUAL, 1.0f, AlphaTest{}, AlphaMode::Opaque },
                { osg::AlphaFunc::GREATER, 0.0f, { 0.0f, Shaders::ALPHA_PASSES_ABOVE }, AlphaMode::Cutout },
                { osg::AlphaFunc::NOTEQUAL, 0.5f, { 0.5f, Shaders::ALPHA_PASSES_BELOW | Shaders::ALPHA_PASSES_ABOVE },
                    AlphaMode::Cutout },
                { osg::AlphaFunc::GEQUAL, 0.0f, AlphaTest{}, AlphaMode::Opaque },
            };
            for (const auto& row : functions)
            {
                osg::ref_ptr<osg::StateSet> stated = new osg::StateSet;
                stated->setAttributeAndModes(new osg::AlphaFunc(row.mFunction, row.mReference));
                material = SurfaceDescription{};
                describeStateSet(*stated, material);
                EXPECT_EQ(material.mAlphaTest, row.mRead) << row.mFunction;
                EXPECT_EQ(material.mAlphaMode, row.mMode) << row.mFunction;
            }
        }

        /// A parent that set a texture `OVERRIDE` keeps it against a child that did not set its own
        /// `PROTECTED`, which is how OpenGL resolves the chain and how `MWRender::overrideTexture`
        /// puts the blood's texture on an effect's root. The lock is the fold's and not the
        /// description's: a fresh fold over the same leaf reads the leaf.
        TEST(RtxStateReadingTest, aParentsOverrideKeepsItsTextureAgainstAChildUnlessTheChildIsProtected)
        {
            osg::ref_ptr<osg::Image> blood = new osg::Image;
            osg::ref_ptr<osg::Image> own = new osg::Image;

            osg::ref_ptr<osg::StateSet> root = new osg::StateSet;
            root->setTextureAttribute(0, new osg::Texture2D(blood), osg::StateAttribute::OVERRIDE);
            root->setTextureAttribute(0, new SceneUtil::TextureType("diffuseMap"), osg::StateAttribute::OVERRIDE);

            osg::ref_ptr<osg::StateSet> leaf = new osg::StateSet;
            leaf->setTextureAttributeAndModes(0, new osg::Texture2D(own));
            leaf->setTextureAttribute(0, new SceneUtil::TextureType("diffuseMap"));

            SurfaceLocks locks;
            SurfaceDescription material;
            EXPECT_TRUE(describeStateSet(*root, material, locks));
            EXPECT_TRUE(describeStateSet(*leaf, material, locks));
            EXPECT_EQ(material.getTexture(SurfaceMap::Diffuse), blood.get());

            // A protected leaf wins back what the root claimed.
            osg::ref_ptr<osg::StateSet> protectedLeaf = new osg::StateSet;
            protectedLeaf->setTextureAttribute(0, new osg::Texture2D(own), osg::StateAttribute::PROTECTED);
            protectedLeaf->setTextureAttribute(0, new SceneUtil::TextureType("diffuseMap"));

            locks = SurfaceLocks{};
            material = SurfaceDescription{};
            describeStateSet(*root, material, locks);
            describeStateSet(*protectedLeaf, material, locks);
            EXPECT_EQ(material.getTexture(SurfaceMap::Diffuse), own.get());

            // The lock is per role: the root's diffuse claims nothing about the leaf's glow.
            osg::ref_ptr<osg::StateSet> glowing = new osg::StateSet;
            glowing->setTextureAttributeAndModes(1, new osg::Texture2D(own));
            glowing->setTextureAttribute(1, new SceneUtil::TextureType("emissiveMap"));

            locks = SurfaceLocks{};
            material = SurfaceDescription{};
            describeStateSet(*root, material, locks);
            describeStateSet(*glowing, material, locks);
            EXPECT_EQ(material.getTexture(SurfaceMap::Diffuse), blood.get());
            EXPECT_EQ(material.getTexture(SurfaceMap::Emissive), own.get());

            // And the one-state-set fold carries no lock, so the leaf on its own reads the leaf.
            material = SurfaceDescription{};
            describeStateSet(*leaf, material);
            EXPECT_EQ(material.getTexture(SurfaceMap::Diffuse), own.get());
        }

        /// The other things a parent can claim: the material's colours, the alpha uniform, the
        /// modes. Each under its own lock, so a `GL_CULL_FACE` a root overrides leaves a leaf's
        /// blend alone.
        TEST(RtxStateReadingTest, aParentsOverrideLocksEachThingItSetsAndNothingElse)
        {
            osg::ref_ptr<SceneUtil::Material> rootColours = new SceneUtil::Material;
            rootColours->setDiffuse(osg::Vec4f(0.25f, 0.25f, 0.25f, 1.0f));
            osg::ref_ptr<SceneUtil::Material> leafColours = new SceneUtil::Material;
            leafColours->setDiffuse(osg::Vec4f(0.75f, 0.75f, 0.75f, 1.0f));

            osg::ref_ptr<osg::StateSet> root = new osg::StateSet;
            root->setAttribute(rootColours, osg::StateAttribute::OVERRIDE);
            root->setMode(GL_CULL_FACE, osg::StateAttribute::OFF | osg::StateAttribute::OVERRIDE);
            root->addUniform(new osg::Uniform("alpha", 0.5f), osg::StateAttribute::OVERRIDE);

            osg::ref_ptr<osg::StateSet> leaf = new osg::StateSet;
            leaf->setAttribute(leafColours);
            leaf->setMode(GL_CULL_FACE, osg::StateAttribute::ON);
            leaf->setAttributeAndModes(new osg::BlendFunc);
            leaf->addUniform(new osg::Uniform("alpha", 0.125f));

            SurfaceLocks locks;
            SurfaceDescription material;
            describeStateSet(*root, material, locks);
            describeStateSet(*leaf, material, locks);

            EXPECT_EQ(material.mDiffuseColour, (EncodedColour{ 0.25f, 0.25f, 0.25f }));
            EXPECT_TRUE(material.mTwoSided);
            EXPECT_FLOAT_EQ(material.mOpacity, 0.5f);
            EXPECT_EQ(material.mAlphaMode, AlphaMode::Blend) << "the blend was claimed by nobody";
        }

        /// The wrap comes off the texture, the one piece of sampler state the content decides per
        /// texture: every banner and every torch flame in the game clamps, and a description that
        /// dropped it repeated their edges.
        TEST(RtxStateReadingTest, theWrapComesOffTheTextureAndAnImageAloneRepeats)
        {
            osg::ref_ptr<osg::Image> image = new osg::Image;

            osg::ref_ptr<osg::Texture2D> clamped = new osg::Texture2D(image);
            clamped->setWrap(osg::Texture::WRAP_S, osg::Texture::CLAMP_TO_EDGE);
            clamped->setWrap(osg::Texture::WRAP_T, osg::Texture::CLAMP);

            osg::ref_ptr<osg::Texture2D> alongT = new osg::Texture2D(image);
            alongT->setWrap(osg::Texture::WRAP_S, osg::Texture::REPEAT);
            alongT->setWrap(osg::Texture::WRAP_T, osg::Texture::CLAMP_TO_BORDER);

            osg::ref_ptr<osg::Texture2D> mirrored = new osg::Texture2D(image);
            mirrored->setWrap(osg::Texture::WRAP_S, osg::Texture::MIRROR);
            mirrored->setWrap(osg::Texture::WRAP_T, osg::Texture::MIRROR);

            SurfaceDescription material;
            material.setTexture(SurfaceMap::Diffuse, clamped.get());
            EXPECT_EQ(material.getTextureUse(SurfaceMap::Diffuse).mWrap, TextureWrap::Clamp);
            EXPECT_EQ(material.getTexture(SurfaceMap::Diffuse), image.get());

            material.setTexture(SurfaceMap::Diffuse, alongT.get());
            EXPECT_EQ(material.getTextureUse(SurfaceMap::Diffuse).mWrap, TextureWrap::ClampT);

            material.setTexture(SurfaceMap::Diffuse, mirrored.get());
            EXPECT_EQ(material.getTextureUse(SurfaceMap::Diffuse).mWrap, TextureWrap::Repeat);

            material.setTexture(SurfaceMap::Diffuse, image.get());
            EXPECT_EQ(material.getTextureUse(SurfaceMap::Diffuse).mWrap, TextureWrap::Repeat);

            material.setTexture(SurfaceMap::Diffuse, static_cast<const osg::Texture*>(nullptr));
            EXPECT_EQ(material.getTexture(SurfaceMap::Diffuse), nullptr);

            EXPECT_EQ(textureWrapOf(true, false), TextureWrap::ClampS);
            EXPECT_TRUE(clampsS(TextureWrap::ClampS));
            EXPECT_FALSE(clampsT(TextureWrap::ClampS));
            EXPECT_TRUE(clampsT(TextureWrap::Clamp));
        }

        /// How a blend composites comes off the function's factors: a destination of `ONE` adds,
        /// and so does `DST_ALPHA` because the frame's alpha is one; a source of `ONE` adds whole.
        /// A `GL_BLEND` mode on its own says only that the surface blends over.
        TEST(RtxStateReadingTest, theBlendKindComesOffTheFunctionsFactors)
        {
            const auto kindOf = [](GLenum source, GLenum destination) {
                osg::ref_ptr<osg::StateSet> state = new osg::StateSet;
                state->setAttributeAndModes(new osg::BlendFunc(source, destination));
                SurfaceDescription material;
                describeStateSet(*state, material);
                EXPECT_EQ(material.mAlphaMode, AlphaMode::Blend);
                return material.mBlend;
            };

            EXPECT_EQ(kindOf(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA), BlendKind::Over);
            EXPECT_EQ(kindOf(GL_SRC_ALPHA, GL_ONE), BlendKind::Add);
            EXPECT_EQ(kindOf(GL_SRC_ALPHA, GL_DST_ALPHA), BlendKind::Add);
            EXPECT_EQ(kindOf(GL_ONE, GL_ONE), BlendKind::AddWhole);

            osg::ref_ptr<osg::StateSet> mode = new osg::StateSet;
            mode->setMode(GL_BLEND, osg::StateAttribute::ON);
            SurfaceDescription material;
            describeStateSet(*mode, material);
            EXPECT_EQ(material.mAlphaMode, AlphaMode::Blend);
            EXPECT_EQ(material.mBlend, BlendKind::Over);
        }

        /// **What a state set states and the trace does not read is said, one fact a bit**: a blend
        /// other than the shipped four, a polygon mode of lines, a fog of its own, a stencil test, a
        /// declined role. What the raster pipeline alone reads — the depth, a polygon offset, a
        /// clockwise front, which is the winding a mirror turns round — and what the reader carries
        /// say nothing, so a vanilla surface states none. A nearer state set restating a fact is the
        /// nearer one's.
        TEST(RtxStateReadingTest, whatAStateSetStatesAndTheTraceDoesNotReadIsSaid)
        {
            const auto unreadOf = [](const osg::StateSet& state) {
                SurfaceDescription material;
                describeStateSet(state, material);
                return material.getUnread();
            };
            const auto bit = [](UnreadState state) { return static_cast<std::uint32_t>(state); };

            osg::ref_ptr<osg::StateSet> vanilla = new osg::StateSet;
            vanilla->setAttributeAndModes(new osg::BlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA));
            vanilla->setAttributeAndModes(new osg::AlphaFunc(osg::AlphaFunc::GREATER, 0.5f));
            vanilla->setAttributeAndModes(new osg::Depth(osg::Depth::LEQUAL, 0.0, 1.0, false));
            vanilla->setAttributeAndModes(new osg::PolygonOffset(-1.0f, -1.0f));
            vanilla->setAttributeAndModes(new osg::CullFace(osg::CullFace::BACK));
            vanilla->setAttribute(new osg::FrontFace(osg::FrontFace::CLOCKWISE));
            EXPECT_EQ(unreadOf(*vanilla), 0u);

            osg::ref_ptr<osg::StateSet> multiply = new osg::StateSet;
            multiply->setAttributeAndModes(new osg::BlendFunc(GL_DST_COLOR, GL_ZERO));
            EXPECT_EQ(unreadOf(*multiply), bit(UnreadState::BlendPair));

            // **By what it does, not by its presence**: the same pair with its mode off composites nothing, and a fog
            // attached with its mode off, or a mode turned off with no fog, fogs nothing.
            osg::ref_ptr<osg::StateSet> multiplyOff = new osg::StateSet;
            multiplyOff->setAttributeAndModes(new osg::BlendFunc(GL_DST_COLOR, GL_ZERO), osg::StateAttribute::OFF);
            EXPECT_EQ(unreadOf(*multiplyOff), 0u);
            osg::ref_ptr<osg::StateSet> fogOff = new osg::StateSet;
            fogOff->setAttributeAndModes(new osg::Fog, osg::StateAttribute::OFF);
            EXPECT_EQ(unreadOf(*fogOff), 0u);
            osg::ref_ptr<osg::StateSet> fogModeOff = new osg::StateSet;
            fogModeOff->setMode(GL_FOG, osg::StateAttribute::OFF);
            EXPECT_EQ(unreadOf(*fogModeOff), 0u);
            osg::ref_ptr<osg::StateSet> fogUnset = new osg::StateSet;
            fogUnset->setAttribute(new osg::Fog);
            EXPECT_EQ(unreadOf(*fogUnset), 0u);

            osg::ref_ptr<osg::StateSet> wire = new osg::StateSet;
            wire->setAttributeAndModes(new osg::Fog);
            osg::ref_ptr<osg::Stencil> stencil = new osg::Stencil;
            stencil->setFunction(osg::Stencil::EQUAL, 1, ~0u);
            wire->setAttributeAndModes(stencil);
            wire->setAttributeAndModes(new osg::CullFace(osg::CullFace::FRONT));
            EXPECT_EQ(
                unreadOf(*wire), bit(UnreadState::Fog) | bit(UnreadState::Stencil) | bit(UnreadState::CulledFront));

            // A stencil test that passes everywhere, which the repack's storm atronach enables for its draw mode,
            // rejects nothing whatever it writes; so does the mode alone, whose test is OpenGL's default.
            osg::ref_ptr<osg::StateSet> passing = new osg::StateSet;
            osg::ref_ptr<osg::Stencil> always = new osg::Stencil;
            always->setFunction(osg::Stencil::ALWAYS, 1, ~0u);
            always->setOperation(osg::Stencil::KEEP, osg::Stencil::KEEP, osg::Stencil::REPLACE);
            passing->setAttributeAndModes(always);
            EXPECT_EQ(unreadOf(*passing), 0u);
            osg::ref_ptr<osg::StateSet> modeAlone = new osg::StateSet;
            modeAlone->setMode(GL_STENCIL_TEST, osg::StateAttribute::ON);
            EXPECT_EQ(unreadOf(*modeAlone), 0u);

            // The four maps a mod's surfaces bind beside the diffuse are read, and say nothing unread.
            osg::ref_ptr<osg::StateSet> layered = new osg::StateSet;
            for (const auto& [unit, name] : std::vector<std::pair<std::uint32_t, const char*>>{
                     { 0, "detailMap" }, { 1, "decalMap" }, { 2, "glossMap" }, { 3, "bumpMap" } })
            {
                layered->setTextureAttributeAndModes(unit, new osg::Texture2D(new osg::Image));
                layered->setTextureAttribute(unit, new SceneUtil::TextureType(name));
            }
            EXPECT_EQ(unreadOf(*layered), 0u);

            for (const UnreadState state : sUnreadStates)
                EXPECT_FALSE(whyUnread(state).empty());
        }

        /// The environment map's tint, the ambient the game overrides for a magic effect, the unit a dark map is
        /// bound at, and the bump map's matrix and luma are all read where the loader and the game put them.
        TEST(RtxStateReadingTest, theEnvironmentTintTheAmbientOverrideAndTheDarkUnitAreRead)
        {
            osg::ref_ptr<osg::Image> sheet = new osg::Image;
            osg::ref_ptr<osg::Image> dark = new osg::Image;

            osg::ref_ptr<osg::StateSet> state = new osg::StateSet;
            state->setTextureAttributeAndModes(1, new osg::Texture2D(dark));
            state->setTextureAttribute(1, new SceneUtil::TextureType("darkMap"));
            state->setTextureAttributeAndModes(2, new osg::Texture2D(sheet));
            state->setTextureAttribute(2, new SceneUtil::TextureType("envMap"));
            state->addUniform(new osg::Uniform("envMapColor", osg::Vec4f(0.25f, 0.5f, 1.0f, 1.0f)));
            state->addUniform(new osg::Uniform("sun.ambient", osg::Vec4f(1.0f, 1.0f, 1.0f, 1.0f)));

            SurfaceDescription material;
            EXPECT_TRUE(describeStateSet(*state, material));
            EXPECT_EQ(material.getTexture(SurfaceMap::Environment), sheet.get());
            EXPECT_EQ(material.mEnvironmentColour, (EncodedColour{ 0.25f, 0.5f, 1.0f }));
            EXPECT_EQ(material.getTexture(SurfaceMap::Dark), dark.get());
            EXPECT_EQ(material.getUnit(SurfaceMap::Dark), 1);
            ASSERT_TRUE(material.mAmbientOverride.has_value());
            EXPECT_EQ(*material.mAmbientOverride, (EncodedColour{ 1.0f, 1.0f, 1.0f }));

            // The matrix as `NifOsg` builds it from the `NiTexturingProperty`'s four numbers, entries row by row, and
            // the luma pair as it is handed over; each map at the unit it is bound at.
            osg::ref_ptr<osg::StateSet> bumped = new osg::StateSet;
            for (const auto& [unit, name] : std::vector<std::pair<std::uint32_t, const char*>>{
                     { 3, "detailMap" }, { 4, "decalMap" }, { 5, "bumpMap" }, { 6, "glossMap" } })
            {
                bumped->setTextureAttributeAndModes(unit, new osg::Texture2D(new osg::Image));
                bumped->setTextureAttribute(unit, new SceneUtil::TextureType(name));
            }
            bumped->addUniform(new osg::Uniform("bumpMapMatrix", osg::Matrix2(0.5f, -0.25f, 0.125f, 2.0f)));
            bumped->addUniform(new osg::Uniform("envMapLumaBias", osg::Vec2f(0.75f, 0.0625f)));
            SurfaceDescription bump;
            EXPECT_TRUE(describeStateSet(*bumped, bump));
            EXPECT_EQ(bump.getUnit(SurfaceMap::Detail), 3);
            EXPECT_EQ(bump.getUnit(SurfaceMap::Decal), 4);
            EXPECT_EQ(bump.getUnit(SurfaceMap::Bump), 5);
            EXPECT_EQ(bump.getUnit(SurfaceMap::Gloss), 6);
            EXPECT_EQ(bump.mBumpMatrix, osg::Vec4f(0.5f, -0.25f, 0.125f, 2.0f));
            EXPECT_EQ(bump.mBumpLuma, osg::Vec2f(0.75f, 0.0625f));
            for (const SurfaceMap map : { SurfaceMap::Detail, SurfaceMap::Decal, SurfaceMap::Bump, SurfaceMap::Gloss })
                EXPECT_NE(bump.getTexture(map), nullptr) << static_cast<std::int32_t>(map);

            // Encoded as each is read: the detail, the gloss and the decal maps as colour, and the bump map as data.
            EXPECT_EQ(bump.encodingOf(SurfaceMap::Detail, SpecularLayout::MetalRoughness), TextureEncoding::Colour);
            EXPECT_EQ(bump.encodingOf(SurfaceMap::Gloss, SpecularLayout::MetalRoughness), TextureEncoding::Colour);
            EXPECT_EQ(bump.encodingOf(SurfaceMap::Decal, SpecularLayout::MetalRoughness), TextureEncoding::Colour);
            EXPECT_EQ(bump.encodingOf(SurfaceMap::Bump, SpecularLayout::MetalRoughness), TextureEncoding::Data);

            // A state set with neither leaves both where they were, as everything else does.
            osg::ref_ptr<osg::StateSet> plain = new osg::StateSet;
            SurfaceDescription untouched;
            describeStateSet(*plain, untouched);
            EXPECT_EQ(untouched.mEnvironmentColour, (EncodedColour{ 1.0f, 1.0f, 1.0f }));
            EXPECT_FALSE(untouched.mAmbientOverride.has_value());
        }

        /// The texture transform is the scale and offset `NifOsg::UVController` built its matrix
        /// from, undone: scaled about the middle of the texture, then offset.
        TEST(RtxStateReadingTest, theTextureTransformIsUndoneToWhatTheControllerBuiltItFrom)
        {
            const osg::Vec3f origin(0.5f, 0.5f, 0.0f);
            osg::Matrixf transform = osg::Matrixf::translate(origin);
            transform.preMultScale(osg::Vec3f(2.0f, 4.0f, 1.0f));
            transform.preMultTranslate(-origin);
            transform.setTrans(transform.getTrans() + osg::Vec3f(-0.25f, 0.5f, 0.0f));

            osg::ref_ptr<osg::StateSet> state = new osg::StateSet;
            state->setTextureAttributeAndModes(0, new osg::Texture2D(new osg::Image));
            state->setTextureAttribute(0, new SceneUtil::TextureType("diffuseMap"));
            SceneUtil::setupTexMatForStateSet(*state, 0, transform);

            // And unit two's own, offset alone, as a controller of the third set writes it.
            SceneUtil::setupTexMatForStateSet(*state, 2, osg::Matrixf::translate(0.0f, 0.75f, 0.0f));

            SurfaceDescription material;
            describeStateSet(*state, material);
            EXPECT_EQ(material.mUnitTransforms[0].mScale, osg::Vec2f(2.0f, 4.0f));
            EXPECT_EQ(material.mUnitTransforms[0].mOffset, osg::Vec2f(-0.25f, 0.5f));
            EXPECT_EQ(material.mUnitTransforms[1], UnitTransform{}) << "a unit no matrix names";
            EXPECT_EQ(material.mUnitTransforms[2].mScale, osg::Vec2f(1.0f, 1.0f));
            EXPECT_EQ(material.mUnitTransforms[2].mOffset, osg::Vec2f(0.0f, 0.75f));
        }

        /// A surface emits by any one of the five things `glowOf` adds past the light it
        /// receives, and by nothing else: a colour its multiplier leaves at nought is none, and an
        /// additive blend counts only where the surface blends at all.
        TEST(RtxStateReadingTest, aSurfaceEmitsByAnyOfTheFiveThingsTheTraceAddsOfItsOwn)
        {
            struct Way
            {
                const char* mName = nullptr;
                void (*mSet)(SurfaceDescription&, const osg::Image&) = nullptr;
                bool mEmits = false;
            };

            const Way ways[] = {
                { "nothing", [](SurfaceDescription&, const osg::Image&) {}, false },
                { "an emissive colour",
                    [](SurfaceDescription& into, const osg::Image&) { into.mEmissiveColour = { 0.5f, 0.0f, 0.0f }; },
                    true },
                { "an emissive colour at a multiplier of nought",
                    [](SurfaceDescription& into, const osg::Image&) {
                        into.mEmissiveColour = { 0.5f, 0.0f, 0.0f };
                        into.mEmissiveMult = 0.0f;
                    },
                    false },
                { "an emissive map",
                    [](SurfaceDescription& into, const osg::Image& image) {
                        into.setTexture(SurfaceMap::Emissive, &image);
                    },
                    true },
                { "colours that are a glow",
                    [](SurfaceDescription& into, const osg::Image&) { into.mVertexColour = VertexColour::Glow; },
                    true },
                { "an ambient override",
                    [](SurfaceDescription& into, const osg::Image&) {
                        into.mAmbientOverride = EncodedColour{ 1.0f, 1.0f, 1.0f };
                    },
                    true },
                { "an additive blend",
                    [](SurfaceDescription& into, const osg::Image&) {
                        into.mAlphaMode = AlphaMode::Blend;
                        into.mBlend = BlendKind::Add;
                    },
                    true },
                { "an additive blend whole",
                    [](SurfaceDescription& into, const osg::Image&) {
                        into.mAlphaMode = AlphaMode::Blend;
                        into.mBlend = BlendKind::AddWhole;
                    },
                    true },
                { "additive factors on a surface that does not blend",
                    [](SurfaceDescription& into, const osg::Image&) { into.mBlend = BlendKind::Add; }, false },
                { "a diffuse map and a tint",
                    [](SurfaceDescription& into, const osg::Image& image) {
                        into.setTexture(SurfaceMap::Diffuse, &image);
                        into.mDiffuseColour = { 0.5f, 0.5f, 0.5f };
                    },
                    false },
            };

            const osg::ref_ptr<osg::Image> image = new osg::Image;
            for (const Way& way : ways)
            {
                SurfaceDescription surface;
                way.mSet(surface, *image);
                EXPECT_EQ(surface.emits(), way.mEmits) << way.mName;
            }
        }

        /// **One rule binds every slot**, encoding and partner: a classic pair converts its diffuse
        /// beside its `_spec` and its `_spec` beside its diffuse; under a metal-roughness layout the
        /// diffuse is a colour and the `_spec` data, with no partner; a lone diffuse is painted; and no
        /// other map has a partner.
        TEST(RtxStateReadingTest, everySlotIsBoundByTheEncodingAndThePartnerOfOneRule)
        {
            const osg::ref_ptr<osg::Image> diffuse = new osg::Image;
            const osg::ref_ptr<osg::Image> specular = new osg::Image;
            const osg::ref_ptr<osg::Image> normal = new osg::Image;
            SurfaceDescription paired;
            paired.setTexture(SurfaceMap::Diffuse, diffuse.get());
            paired.setTexture(SurfaceMap::Specular, specular.get());
            paired.setTexture(SurfaceMap::Normal, normal.get());

            EXPECT_EQ(
                paired.encodingOf(SurfaceMap::Diffuse, SpecularLayout::Classic), TextureEncoding::ConvertedColour);
            EXPECT_EQ(paired.partnerOf(SurfaceMap::Diffuse, SpecularLayout::Classic), specular.get());
            EXPECT_EQ(
                paired.encodingOf(SurfaceMap::Specular, SpecularLayout::Classic), TextureEncoding::ConvertedSpecular);
            EXPECT_EQ(paired.partnerOf(SurfaceMap::Specular, SpecularLayout::Classic), diffuse.get());
            EXPECT_EQ(paired.partnerOf(SurfaceMap::Normal, SpecularLayout::Classic), nullptr);

            EXPECT_EQ(paired.encodingOf(SurfaceMap::Diffuse, SpecularLayout::MetalRoughness), TextureEncoding::Colour);
            EXPECT_EQ(paired.partnerOf(SurfaceMap::Diffuse, SpecularLayout::MetalRoughness), nullptr);
            EXPECT_EQ(paired.encodingOf(SurfaceMap::Specular, SpecularLayout::MetalRoughness), TextureEncoding::Data);
            EXPECT_EQ(paired.partnerOf(SurfaceMap::Specular, SpecularLayout::MetalRoughness), nullptr);

            SurfaceDescription lone;
            lone.setTexture(SurfaceMap::Diffuse, diffuse.get());
            EXPECT_EQ(lone.encodingOf(SurfaceMap::Diffuse, SpecularLayout::Classic), TextureEncoding::Colour);
            EXPECT_EQ(lone.partnerOf(SurfaceMap::Diffuse, SpecularLayout::Classic), nullptr);
        }

        /// **A uniform is found by its name and keeps its flags**, and the lookup allocates nothing:
        /// it is asked of every state set of every drawable's chain, every frame. A name longer than
        /// any small-string buffer holds, twenty-four characters, is found without one being built.
        TEST(RtxStateReadingTest, aUniformIsFoundByNameWithItsFlagsAndAllocatesNothing)
        {
            osg::ref_ptr<osg::StateSet> stateSet = new osg::StateSet;
            EXPECT_EQ(findUniform(*stateSet, "alpha"), nullptr) << "an empty list";

            osg::ref_ptr<osg::Uniform> alpha = new osg::Uniform("alpha", 0.5f);
            osg::ref_ptr<osg::Uniform> named = new osg::Uniform("aVeryLongUniformNameHere", 2);
            stateSet->addUniform(alpha, osg::StateAttribute::ON | osg::StateAttribute::OVERRIDE);
            stateSet->addUniform(named);

            const osg::StateSet::RefUniformPair* foundAlpha = nullptr;
            const osg::StateSet::RefUniformPair* foundNamed = nullptr;
            const osg::StateSet::RefUniformPair* missing = nullptr;
            EXPECT_EQ(Testing::allocationsIn([&] {
                foundAlpha = findUniform(*stateSet, "alpha");
                foundNamed = findUniform(*stateSet, "aVeryLongUniformNameHere");
                missing = findUniform(*stateSet, "alphaRef");
            }),
                0u);

            ASSERT_NE(foundAlpha, nullptr);
            EXPECT_EQ(foundAlpha->first.get(), alpha.get());
            EXPECT_EQ(foundAlpha->second, osg::StateAttribute::OVERRIDE) << "the flags a lock reads";
            ASSERT_NE(foundNamed, nullptr);
            EXPECT_EQ(foundNamed->first.get(), named.get());
            EXPECT_EQ(missing, nullptr) << "a name that begins another is not that name";
        }
    }
}
