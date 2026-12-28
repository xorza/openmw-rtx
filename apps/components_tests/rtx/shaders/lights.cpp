#include <gtest/gtest.h>

#include <components/rtx/scene/light.hpp>
#include <components/rtx/shaders/scene.h>

namespace Rtx::Shaders
{
    namespace
    {
        /// **A light's traits are its kind and, a byte up, its class bits**, and a view shows it
        /// where its ray mask keeps any one of them: a static's lamp goes dark under `tws`, which
        /// keeps every class but the statics', and an actor's stays. A light made by hand answers to
        /// every class, so a test's lamp lights whatever it is shot under. **A lamp with no body is the one kind the
        /// air does not show**, a lamp to everything else that asks: no fill, and shown by its class.
        TEST(RtxLightTraitsTest, aLightIsShownWhereTheViewKeepsAClassItAnswersTo)
        {
            EXPECT_EQ(lightTraits(LIGHT_FILL, MASK_EFFECT), 0x2001u) << "the effects' 0x20 a byte up, and the fill";
            EXPECT_EQ(lightFill(lightTraits(LIGHT_FILL, MASK_EFFECT)), 1.0f);
            EXPECT_EQ(lightFill(lightTraits(LIGHT_LAMP, MASK_EVERY_CLASS)), 0.0f);

            const uint withoutStatics = MASK_EVERY_CLASS & ~MASK_STATIC;
            EXPECT_EQ(lightShown(lightTraits(LIGHT_LAMP, MASK_STATIC), MASK_EVERY_CLASS), 1.0f);
            EXPECT_EQ(lightShown(lightTraits(LIGHT_LAMP, MASK_STATIC), withoutStatics), 0.0f);
            EXPECT_EQ(lightShown(lightTraits(LIGHT_LAMP, MASK_ACTOR), withoutStatics), 1.0f);
            EXPECT_EQ(lightShown(lightTraits(LIGHT_FILL, MASK_STATIC), withoutStatics), 0.0f)
                << "the fill bit is no class";

            EXPECT_EQ(lightTraits(LIGHT_BODILESS, MASK_EFFECT), 0x2002u) << "the effects' 0x20 a byte up, and no body";
            EXPECT_EQ(lightSeenInAir(lightTraits(LIGHT_BODILESS, MASK_EVERY_CLASS)), 0.0f);
            EXPECT_EQ(lightSeenInAir(lightTraits(LIGHT_LAMP, MASK_EVERY_CLASS)), 1.0f);
            EXPECT_EQ(lightSeenInAir(lightTraits(LIGHT_FILL, MASK_EVERY_CLASS)), 1.0f);
            EXPECT_EQ(lightFill(lightTraits(LIGHT_BODILESS, MASK_EVERY_CLASS)), 0.0f);
            EXPECT_EQ(lightBodied(lightTraits(LIGHT_LAMP, MASK_EVERY_CLASS)), 1.0f);
            EXPECT_EQ(lightBodied(lightTraits(LIGHT_FILL, MASK_EVERY_CLASS)), 0.0f);
            EXPECT_EQ(lightBodied(lightTraits(LIGHT_BODILESS, MASK_EVERY_CLASS)), 0.0f);
            EXPECT_EQ(lightShown(lightTraits(LIGHT_BODILESS, MASK_STATIC), withoutStatics), 0.0f);
            EXPECT_EQ(lightShown(lightTraits(LIGHT_BODILESS, MASK_ACTOR), withoutStatics), 1.0f);

            EXPECT_EQ(Light{}.mTraits, lightTraits(LIGHT_LAMP, MASK_EVERY_CLASS));
            EXPECT_EQ(lightSeenInAir(Light{}.mTraits), 1.0f);
            EXPECT_EQ(lightShown(Light{}.mTraits, MASK_ACTOR), 1.0f);
        }
    }
}
