#include <span>

#include <gtest/gtest.h>

#include <osg/Vec2d>

#include <apps/openmw/mwrender/rtx/rippleemitters.hpp>
#include <apps/openmw/mwrender/sceneframe.hpp>
#include <components/misc/worldposition.hpp>
#include <components/rtx/scene/ripple.hpp>

namespace MWRender
{
    namespace
    {
        constexpr WaterState sWater{ .mHeight = 100.0f, .mEnabled = true, .mToggled = true };

        /// **A strike rings the water where it landed, near enough the surface**: within twenty units
        /// of it, above or below, a ring of twelve at its place on the water; 19 under it rings and 20
        /// over it does not. Pressed once, on the frame after it. **Where it landed whole**: a hundred cells
        /// out, at a 256th short of a float along x and a 512th past one along y, the ring stands on no float.
        TEST(RtxRippleEmittersTest, aStrikeNearTheSurfaceRingsWhereItLandedOnce)
        {
            RippleEmitters emitters;
            emitters.splash(Misc::WorldPosition(10.0, -5.0, 81.0));
            emitters.splash(Misc::WorldPosition(30.0, 40.0, 120.0));
            emitters.update(sWater, true);

            const std::span<const Rtx::RippleImpulse> rings = emitters.getImpulses();
            ASSERT_EQ(rings.size(), 1u);
            EXPECT_EQ(rings[0].mAt, osg::Vec2d(10.0, -5.0));
            EXPECT_EQ(rings[0].mSize, 12.0f);

            emitters.update(sWater, true);
            EXPECT_TRUE(emitters.getImpulses().empty()) << "a strike rang twice";

            emitters.splash(Misc::WorldPosition(-966934.37109375, 94475.689453125, 100.0));
            emitters.update(sWater, true);
            ASSERT_EQ(emitters.getImpulses().size(), 1u);
            EXPECT_EQ(emitters.getImpulses()[0].mAt, osg::Vec2d(-966934.37109375, 94475.689453125));
        }

        /// **A frame the simulation stood still on presses nothing and keeps its strikes** for the
        /// frame it runs again; hidden water drops them, as a world not drawn does (`dropStrikes`).
        TEST(RtxRippleEmittersTest, aStillFrameKeepsItsStrikesAndHiddenWaterDropsThem)
        {
            RippleEmitters emitters;
            emitters.splash(Misc::WorldPosition(1.0, 2.0, 100.0));
            emitters.update(sWater, false);
            EXPECT_TRUE(emitters.getImpulses().empty());
            emitters.update(sWater, true);
            EXPECT_EQ(emitters.getImpulses().size(), 1u) << "the still frame lost its strike";

            emitters.splash(Misc::WorldPosition(1.0, 2.0, 100.0));
            emitters.update(WaterState{ .mHeight = 100.0f, .mEnabled = true, .mToggled = false }, true);
            EXPECT_TRUE(emitters.getImpulses().empty());
            emitters.update(sWater, true);
            EXPECT_TRUE(emitters.getImpulses().empty()) << "hidden water kept a strike";

            emitters.splash(Misc::WorldPosition(1.0, 2.0, 100.0));
            emitters.dropStrikes();
            emitters.update(sWater, true);
            EXPECT_TRUE(emitters.getImpulses().empty()) << "a dropped strike rang";
        }
    }
}
