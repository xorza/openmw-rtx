#include <cstdint>
#include <vector>

#include <gtest/gtest.h>

#include <osg/StateSet>
#include <osg/Texture2D>
#include <osg/ref_ptr>

#include <components/sceneutil/texturetype.hpp>
#include <components/sceneutil/util.hpp>

namespace SceneUtil
{
    namespace
    {
        constexpr std::uint32_t glowUnit = 2;

        /// A permanent glow on unit 2 that has no node or resources, which neither of the calls
        /// tested here reads.
        osg::ref_ptr<GlowUpdater> glow()
        {
            const std::vector<osg::ref_ptr<osg::Texture2D>> textures{ new osg::Texture2D };
            return new GlowUpdater(static_cast<std::int32_t>(glowUnit), osg::Vec4f(0.25f, 0.5f, 0.75f, 1.0f), textures,
                nullptr, -1.0f, nullptr);
        }

        /// A state set whose own texture stands on unit 0, below the glow's.
        osg::ref_ptr<osg::StateSet> stateWithBaseTexture()
        {
            osg::ref_ptr<osg::StateSet> state = new osg::StateSet;
            state->setTextureAttribute(0, new osg::Texture2D, osg::StateAttribute::ON);
            return state;
        }

        /// A glow's defaults name its unit `envMap`, which the shaders and the ray tracer's reader
        /// both take the unit's role from, beside the colour it is drawn in.
        TEST(SceneUtilGlowUpdaterTest, defaultsNameTheGlowUnitEnvMap)
        {
            const osg::ref_ptr<GlowUpdater> updater = glow();
            const osg::ref_ptr<osg::StateSet> state = stateWithBaseTexture();

            updater->setDefaults(state.get());

            const auto* type
                = dynamic_cast<const TextureType*>(state->getTextureAttribute(glowUnit, TextureType::AttributeType));
            ASSERT_NE(type, nullptr);
            EXPECT_EQ(type->getName(), "envMap");
            EXPECT_NE(state->getUniform("envMapColor"), nullptr);
        }

        /// Removing a glow takes its texture, its unit's `envMap` role and its colour, and leaves
        /// no empty unit behind the state set's own: a role left on the unit would name the next
        /// texture bound there an environment map.
        TEST(SceneUtilGlowUpdaterTest, removingTheGlowLeavesNothingOnItsUnit)
        {
            const osg::ref_ptr<GlowUpdater> updater = glow();
            const osg::ref_ptr<osg::StateSet> state = stateWithBaseTexture();
            updater->setDefaults(state.get());
            state->setTextureAttribute(glowUnit, updater->getTextures().front(), osg::StateAttribute::ON);

            updater->removeTexture(state.get());

            EXPECT_EQ(state->getTextureAttribute(glowUnit, osg::StateAttribute::TEXTURE), nullptr);
            EXPECT_EQ(state->getTextureAttribute(glowUnit, TextureType::AttributeType), nullptr);
            EXPECT_EQ(state->getUniform("envMapColor"), nullptr);
            EXPECT_EQ(state->getTextureAttributeList().size(), 1u);
            EXPECT_NE(state->getTextureAttribute(0, osg::StateAttribute::TEXTURE), nullptr);
        }
    }
}
