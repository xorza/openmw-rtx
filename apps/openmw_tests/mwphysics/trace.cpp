#include <array>

#include <gtest/gtest.h>

#include <osg/Vec3d>
#include <osg/Vec3f>

#include <apps/openmw/mwphysics/trace.h>

#include "farroom.hpp"

namespace MWPhysics
{
    namespace
    {
        /// **A trace that meets nothing ends where it was sent, and one that meets a wall ends on its own
        /// line, at places no float holds**, whether or not it tries a short trace first. Fifty units east is
        /// short of the wall and ends at -966,884.37109375. Two hundred units east meets the wall's near face
        /// 99 units out with the body's own ten before it, so it ends 89 units out, 0.445 of the way. The
        /// tracer keeps that part as a float, which steps by 2^-25 there, so the end stands within one such
        /// step of the whole way, 200 x 2^-25 units, and the wall's face where Bullet's sweep found it, held
        /// to a millionth of a unit. What neither can move is the line: y and z stay the start's to the bit.
        TEST(PhysicsActorTracerTest, aTraceFarFromTheOriginEndsAtPlacesNoFloatHolds)
        {
            const Testing::FarRoom room;
            const osg::Vec3d start = Testing::FarRoom::start();
            ASSERT_NE(static_cast<double>(static_cast<float>(start.x())), start.x());
            ASSERT_NE(static_cast<double>(static_cast<float>(start.y())), start.y());

            for (const bool shortFirst : std::array{ false, true })
            {
                SCOPED_TRACE(shortFirst ? "a short trace first" : "the whole trace at once");

                const osg::Vec3d clear = start + osg::Vec3d(50.0, 0.0, 0.0);
                ActorTracer missed;
                missed.doTrace(&room.getBody(), start, clear, &room.getWorld(), shortFirst);
                EXPECT_EQ(missed.mFraction, 1.0f);
                EXPECT_EQ(missed.mHitObject, nullptr);
                EXPECT_EQ(missed.mEndPos, osg::Vec3d(-966884.37109375, start.y(), start.z()));
                EXPECT_EQ(missed.mHitPoint, clear);
                EXPECT_EQ(missed.mPlaneNormal, osg::Vec3f(0.0f, 0.0f, 1.0f));

                ActorTracer met;
                met.doTrace(&room.getBody(), start, start + osg::Vec3d(200.0, 0.0, 0.0), &room.getWorld(), shortFirst);
                EXPECT_EQ(met.mHitObject, &room.getWall());
                EXPECT_NEAR(met.mFraction, 89.0f / 200.0f, 0x1p-25f);
                EXPECT_NEAR(met.mEndPos.x(), start.x() + 89.0, 200.0 * 0x1p-25);
                EXPECT_EQ(met.mEndPos.y(), start.y());
                EXPECT_EQ(met.mEndPos.z(), start.z());
                EXPECT_NEAR(met.mHitPoint.x(), start.x() + 99.0, 1e-6);
                EXPECT_EQ(met.mPlaneNormal, osg::Vec3f(-1.0f, 0.0f, 0.0f));
            }
        }
    }
}
