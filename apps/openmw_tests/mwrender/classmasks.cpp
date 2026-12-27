#include <gtest/gtest.h>

#include <apps/openmw/mwrender/rtx/world/classmasks.hpp>
#include <apps/openmw/mwrender/vismask.hpp>
#include <components/rtx/scene/mesh.hpp>
#include <components/rtx/shaders/scene.h>

namespace MWRender
{
    namespace
    {
        /// **What a view's mask says to the trace.** The local map's inclusion mask is the ground,
        /// the buildings and the still water: its rays meet the statics and the water and nothing
        /// else, and no lamp lights it, because it leaves out `Mask_Lighting`. The game's own eye,
        /// which leaves nothing out, meets every class, draws the sprites, and is lit by every lamp.
        /// Under `tws` it meets everything but the statics. A tree's billboards are statics: a view
        /// that keeps them alone meets that class and nothing else.
        TEST(MWRenderClassMasksTest, aViewsMaskSaysWhichClassesItMeetsAndWhetherLampsLightIt)
        {
            const ViewDescription map = describeView(
                Mask_Scene | Mask_SimpleWater | Mask_Terrain | Mask_Object | Mask_Static | Mask_Billboard);
            EXPECT_EQ(map.mRayMask, Rtx::classBit(Rtx::InstanceClass::Static) | Rtx::Shaders::MASK_WATER);
            EXPECT_FALSE(map.mLamps);

            const ViewDescription billboards = describeView(Mask_Billboard);
            EXPECT_EQ(billboards.mRayMask, Rtx::classBit(Rtx::InstanceClass::Static));
            EXPECT_FALSE(billboards.mLamps);

            const ViewDescription eye = describeView(~0u);
            EXPECT_EQ(eye.mRayMask,
                Rtx::classBit(Rtx::InstanceClass::Static) | Rtx::classBit(Rtx::InstanceClass::Actor)
                    | Rtx::classBit(Rtx::InstanceClass::Effect) | Rtx::classBit(Rtx::InstanceClass::FirstPerson)
                    | Rtx::Shaders::MASK_WATER | Rtx::Shaders::MASK_PARTICLE);
            EXPECT_TRUE(eye.mLamps);

            // `tws`: the statics' class goes, and the player keeps the actors' class on.
            const ViewDescription hidden = describeView(~sToggleWorldMask);
            EXPECT_EQ(hidden.mRayMask,
                Rtx::classBit(Rtx::InstanceClass::Actor) | Rtx::classBit(Rtx::InstanceClass::Effect)
                    | Rtx::classBit(Rtx::InstanceClass::FirstPerson) | Rtx::Shaders::MASK_WATER
                    | Rtx::Shaders::MASK_PARTICLE);
            EXPECT_TRUE(hidden.mLamps);
        }
    }
}
