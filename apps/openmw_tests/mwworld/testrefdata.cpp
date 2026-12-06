#include <cstdint>

#include <gtest/gtest.h>

#include <osg/Vec3d>
#include <osg/Vec3f>

#include <apps/openmw/mwworld/refdata.hpp>
#include <components/esm/position.hpp>
#include <components/esm3/cellref.hpp>
#include <components/esm3/objectstate.hpp>

namespace MWWorld
{
    namespace
    {
        ESM::CellRef makeRef()
        {
            ESM::CellRef ref;
            ref.blank();
            ref.mPos = ESM::Position{ .pos = { 1.5f, -2.25f, 3.0f }, .rot = { 0.25f, 0.5f, 0.75f } };
            return ref;
        }

        // A 256th short of a float along x, where a float steps by a sixteenth, and a 512th past one along y,
        // where it steps by a 128th.
        constexpr Misc::WorldPosition sFar(-966934.37109375, 94475.689453125, 8477.25);

        /// **A reference stands where its record states until it is moved, and a place it is moved to is kept
        /// whole while the record reads it narrowed**, the rotation as it was.
        TEST(MWWorldRefDataTest, aPlaceIsKeptWholeAndTheRecordReadsItNarrowed)
        {
            RefData data(makeRef());
            EXPECT_EQ(data.getWorldPosition(), Misc::WorldPosition(1.5, -2.25, 3.0));
            EXPECT_FALSE(data.hasChanged());

            data.setWorldPosition(sFar);
            EXPECT_EQ(data.getWorldPosition(), sFar);
            EXPECT_EQ(data.getPosition().asVec3(), osg::Vec3f(-966934.375f, 94475.6875f, 8477.25f));
            EXPECT_EQ(data.getPosition().asRotationVec3(), osg::Vec3f(0.25f, 0.5f, 0.75f));
            EXPECT_TRUE(data.hasChanged());

            EXPECT_EQ(RefData().getWorldPosition(), Misc::WorldPosition());
        }

        /// **A turn leaves the place**, as a script turns and moves one object on one frame, **and a position a
        /// record states stands the reference on its floats.**
        TEST(MWWorldRefDataTest, aTurnLeavesThePlaceAndAStatedPositionReplacesIt)
        {
            RefData data(makeRef());
            data.setWorldPosition(sFar);

            data.setRotation(osg::Vec3f(0.125f, -0.5f, 1.5f));
            EXPECT_EQ(data.getWorldPosition(), sFar);
            EXPECT_EQ(data.getPosition().asVec3(), osg::Vec3f(-966934.375f, 94475.6875f, 8477.25f));
            EXPECT_EQ(data.getPosition().asRotationVec3(), osg::Vec3f(0.125f, -0.5f, 1.5f));

            RefData turned(makeRef());
            turned.setRotation(osg::Vec3f(1.0f, 2.0f, 3.0f));
            EXPECT_TRUE(turned.hasChanged());

            data.setPosition(ESM::Position{ .pos = { -966934.3125f, 8.0f, 16.0f }, .rot = { 1.0f, 2.0f, 3.0f } });
            EXPECT_EQ(data.getWorldPosition(), Misc::WorldPosition(-966934.3125, 8.0, 16.0));
            EXPECT_EQ(data.getPosition().asRotationVec3(), osg::Vec3f(1.0f, 2.0f, 3.0f));
        }

        /// **Sixty-four moves of a 64th of a unit are one unit, where a float steps by a sixteenth**: added to the
        /// record's float each is a quarter of its step and lost, and added to the place they sum to the bit, the
        /// record following a step at a time.
        TEST(MWWorldRefDataTest, movesSmallerThanAFloatsStepAddUp)
        {
            RefData data(makeRef());
            data.setWorldPosition(Misc::WorldPosition(-966934.375, 0.0, 0.0));
            const float offset = 1.0f / 64.0f;
            ASSERT_EQ(data.getPosition().pos[0] + offset, data.getPosition().pos[0]);

            for (std::int32_t move = 0; move < 64; ++move)
                data.setWorldPosition(data.getWorldPosition() + osg::Vec3d(double{ offset }, 0.0, 0.0));

            EXPECT_EQ(data.getWorldPosition(), Misc::WorldPosition(-966933.375, 0.0, 0.0));
            EXPECT_EQ(data.getPosition().pos[0], -966933.375f);
        }

        /// **A copy stands where the reference does, and a save keeps the record**: the state written holds the
        /// narrowed floats, and a reference read from it stands on them.
        TEST(MWWorldRefDataTest, aCopyKeepsThePlaceAndASaveKeepsTheRecord)
        {
            RefData data(makeRef());
            data.setWorldPosition(sFar);

            const RefData copied(data);
            EXPECT_EQ(copied.getWorldPosition(), sFar);
            RefData assigned;
            assigned = data;
            EXPECT_EQ(assigned.getWorldPosition(), sFar);

            ESM::ObjectState state;
            data.write(state);
            EXPECT_EQ(state.mPosition.asVec3(), osg::Vec3f(-966934.375f, 94475.6875f, 8477.25f));

            const RefData loaded(state, false);
            EXPECT_EQ(loaded.getWorldPosition(), Misc::WorldPosition(-966934.375, 94475.6875, 8477.25));
            EXPECT_EQ(loaded.getPosition().asRotationVec3(), osg::Vec3f(0.25f, 0.5f, 0.75f));
        }
    }
}
