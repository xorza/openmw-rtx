#include <gtest/gtest.h>

#include <osg/Vec3d>

#include <apps/openmw/mwphysics/mtphysics.hpp>
#include <apps/openmw/mwphysics/ptrholder.hpp>
#include <apps/openmw/mwworld/ptr.hpp>

namespace MWPhysics
{
    namespace
    {
        /// **What the physics holds of a body is its place in doubles, the one a frame is shown at included.**
        /// A float steps by a sixteenth past 524,288, so -966,934.37109375 and -966,934.33984375, a 256th
        /// short of one float and a 256th past the next, are places no float holds; a quarter of the way from
        /// the first to the second is -966,934.36328125, which none holds either.
        TEST(PhysicsPtrHolderTest, aHolderKeepsPlacesBetweenTwoFloats)
        {
            const osg::Vec3d first(-966934.37109375, 94475.6875, 8477.25);
            const osg::Vec3d second(-966934.33984375, 94475.6875, 8477.25);
            ASSERT_EQ(static_cast<float>(first.x()), -966934.375f);
            ASSERT_EQ(static_cast<float>(second.x()), -966934.3125f);

            PtrHolder holder(MWWorld::Ptr(), Misc::WorldPosition(1.0, 2.0, 3.0));
            EXPECT_EQ(holder.getPosition(), osg::Vec3d(1.0, 2.0, 3.0));
            EXPECT_EQ(holder.getPreviousPosition(), osg::Vec3d(1.0, 2.0, 3.0));
            EXPECT_EQ(holder.getSimulationPosition(), Misc::WorldPosition(1.0, 2.0, 3.0));

            const PtrHolder begun{ MWWorld::Ptr(), Misc::WorldPosition(first) };
            EXPECT_EQ(begun.getPosition(), first);
            EXPECT_EQ(begun.getPreviousPosition(), first);
            EXPECT_EQ(begun.getSimulationPosition(), Misc::WorldPosition(first));

            holder.setPosition(first);
            holder.setPosition(second);
            EXPECT_EQ(holder.getPreviousPosition(), first);
            EXPECT_EQ(holder.getPosition(), second);
            EXPECT_EQ(holder.getSimulationPosition(), Misc::WorldPosition(1.0, 2.0, 3.0))
                << "a step shows nothing by itself";

            const osg::Vec3d between = first * 0.75 + second * 0.25;
            ASSERT_EQ(between, osg::Vec3d(-966934.36328125, 94475.6875, 8477.25));
            holder.setSimulationPosition(Misc::WorldPosition(between));
            EXPECT_EQ(holder.getSimulationPosition(), Misc::WorldPosition(between));
        }

        /// **A frame between two steps is shown the step's part past the earlier place, and no part of the
        /// place itself.** The two places stand a thirty-second of a unit apart. A quarter of a step on is
        /// 0.0078125 past the first. A tenth as a float is 0.1 and 1.5e-9, so 0.003125 and 4.7e-11 past, which
        /// rounds to -966,934.36796875 where a double steps by 1.2e-10: weighted by that float and by one less
        /// it, which add to 2.2e-8 short of one, the place came out 0.0216 units off. Before the first step and
        /// past the second it is the step's own end.
        TEST(PhysicsPtrHolderTest, aFrameBetweenTwoStepsIsThePartOfTheStepPastTheEarlierPlace)
        {
            const osg::Vec3d first(-966934.37109375, 94475.6875, 8477.25);
            const osg::Vec3d second(-966934.33984375, 94475.6875, 8477.25);
            PtrHolder holder{ MWWorld::Ptr(), Misc::WorldPosition() };
            holder.setPosition(first);
            holder.setPosition(second);

            EXPECT_EQ(
                interpolateMovements(holder, 0.25f, 1.0f), Misc::WorldPosition(-966934.36328125, 94475.6875, 8477.25));
            EXPECT_EQ(
                interpolateMovements(holder, 0.1f, 1.0f), Misc::WorldPosition(-966934.36796875, 94475.6875, 8477.25));
            EXPECT_EQ(
                interpolateMovements(holder, 0.5f, 2.0f), Misc::WorldPosition(-966934.36328125, 94475.6875, 8477.25))
                << "a part of the step's own length";
            EXPECT_EQ(interpolateMovements(holder, 0.0f, 1.0f), Misc::WorldPosition(first));
            EXPECT_EQ(interpolateMovements(holder, -0.5f, 1.0f), Misc::WorldPosition(first));
            EXPECT_EQ(interpolateMovements(holder, 1.0f, 1.0f), Misc::WorldPosition(second));
            EXPECT_EQ(interpolateMovements(holder, 3.0f, 1.0f), Misc::WorldPosition(second));
        }
    }
}
