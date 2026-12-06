#include <gtest/gtest.h>

#include <osg/Vec3d>
#include <osg/Vec3f>

#include <apps/openmw/mwphysics/stepper.hpp>

#include "farroom.hpp"

namespace MWPhysics
{
    namespace
    {
        /// **A step far from the origin lands where its velocity carries it, at a place no float holds.** 16
        /// and 8 units a second over a quarter of a second are 4 and 2 units, which x and y take to the bit.
        /// The body rises the 34 units of a step, crosses with nothing in its way, and comes down on the floor
        /// half a unit under where it stood, less the 0.2 units the stepper keeps off what it lands on: 0.3
        /// under. The way down is a float's part of the 100.5 units swept, one step of which is 3e-6 units, so
        /// the height is held to a hundred-thousandth. All of the time is spent.
        TEST(PhysicsStepperTest, aStepFarFromTheOriginLandsWhereItsVelocityCarriesIt)
        {
            const Testing::FarRoom room;
            Stepper stepper(&room.getWorld(), &room.getBody());

            osg::Vec3d position = Testing::FarRoom::start();
            osg::Vec3f velocity(16.0f, 8.0f, 0.0f);
            float remainingTime = 0.25f;
            const bool onGround = true;
            ASSERT_TRUE(stepper.step(position, velocity, remainingTime, onGround, true));

            EXPECT_EQ(position.x(), -966930.37109375);
            EXPECT_EQ(position.y(), 94477.69140625);
            EXPECT_NEAR(position.z(), Testing::FarRoom::sZ - 0.3, 1e-5);
            EXPECT_EQ(velocity.x(), 16.0f);
            EXPECT_EQ(velocity.y(), 8.0f);
            EXPECT_EQ(remainingTime, 0.0f);

            osg::Vec3d still = Testing::FarRoom::start();
            osg::Vec3f none(0.0f, 0.0f, -5.0f);
            float left = 0.25f;
            EXPECT_FALSE(stepper.step(still, none, left, onGround, true)) << "nothing to step over along x and y";
            EXPECT_EQ(still, Testing::FarRoom::start());
            EXPECT_EQ(left, 0.25f);
        }
    }
}
