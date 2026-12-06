#include <limits>

#include <gtest/gtest.h>

#include <osg/Matrixd>
#include <osg/Matrixf>
#include <osg/Vec2i>
#include <osg/Vec3d>
#include <osg/Vec3f>

#include <components/rtx/scene/sceneorigin.hpp>
#include <components/rtx/scene/worldtransform.hpp>

namespace Rtx
{
    namespace
    {
        /// **The corner nearest a place is within half a tile of it along both axes, 4,096 units, and a place
        /// midway takes the corner after it.** 4,095.5 is 0.49994 of a tile, the world's own corner; 4,096 is
        /// half, the corner a tile out; -4,096 is half the other way and the world's own again, and -4,096.5 the
        /// corner before it. A far land's eye at -966,934 and 94,476 is 118.03 and 11.53 tiles out, the corner
        /// at -118 and 12.
        TEST(RtxSceneOriginTest, theCornerNearestAPlaceIsWithinHalfATileOfItAlongBothAxes)
        {
            const SceneOrigin world;
            EXPECT_EQ(world.getWorld(), Misc::WorldPosition());
            EXPECT_EQ(world.getTile(), osg::Vec2i(0, 0));
            EXPECT_EQ(SceneOrigin::nearest(Misc::WorldPosition(4095.5, -4096.0, 90000.0)), world) << "at any height";

            EXPECT_EQ(SceneOrigin::nearest(Misc::WorldPosition(4096.0, 100.0, 0.0)).getWorld(),
                Misc::WorldPosition(8192.0, 0.0, 0.0));
            EXPECT_EQ(SceneOrigin::nearest(Misc::WorldPosition(100.0, -4096.5, 0.0)).getWorld(),
                Misc::WorldPosition(0.0, -8192.0, 0.0));
            EXPECT_EQ(SceneOrigin::nearest(Misc::WorldPosition(4096.0, -4096.5, 0.0)).getTile(), osg::Vec2i(1, -1))
                << "each axis its own";

            const SceneOrigin far = SceneOrigin::nearest(Misc::WorldPosition(-966934.37, 94475.68, 8477.29));
            EXPECT_EQ(far.getTile(), osg::Vec2i(-118, 12));
            EXPECT_EQ(far.getWorld(), Misc::WorldPosition(-966656.0, 98304.0, 0.0));
        }

        /// **A place with no number along an axis is laid about the world's own there**, a camera the game
        /// handed a number that is none, **and a place past the last tile about the last corner**: 2^20 tiles,
        /// which is 8,589,934,592 units.
        TEST(RtxSceneOriginTest, aPlaceWithNoNumberOrPastTheLastTileStillHasACorner)
        {
            const double none = std::numeric_limits<double>::quiet_NaN();
            const double endless = std::numeric_limits<double>::infinity();
            EXPECT_EQ(SceneOrigin::nearest(Misc::WorldPosition(none, 81920.0, 0.0)).getTile(), osg::Vec2i(0, 10));
            EXPECT_EQ(SceneOrigin::nearest(Misc::WorldPosition(81920.0, none, 0.0)).getTile(), osg::Vec2i(10, 0));
            EXPECT_EQ(SceneOrigin::nearest(Misc::WorldPosition(endless, -endless, 0.0)), SceneOrigin());

            const SceneOrigin last = SceneOrigin::nearest(Misc::WorldPosition(1e30, -1e30, 0.0));
            EXPECT_EQ(last.getTile(), osg::Vec2i(1048576, -1048576));
            EXPECT_EQ(last.getWorld(), Misc::WorldPosition(8589934592.0, -8589934592.0, 0.0));
            EXPECT_EQ(SceneOrigin::nearest(Misc::WorldPosition(8589934592.0 + 8192.0, 0.0, 0.0)).getTile(),
                osg::Vec2i(1048576, 0));
            EXPECT_EQ(SceneOrigin::nearest(Misc::WorldPosition(8589934592.0 - 8192.0, 0.0, 0.0)).getTile(),
                osg::Vec2i(1048575, 0));
        }

        /// **A place about the origin keeps what a float in the world's own coordinates rounds away.**
        /// -966,934.37109375 is a 256th short of -966,934.375, and a float steps by a sixteenth there, so it
        /// rounds to the latter; less the origin's -966,656 it is -278.37109375, which a float holds, and the
        /// way back to the world is exact. Heights are the world's.
        TEST(RtxSceneOriginTest, aPlaceAboutTheOriginKeepsWhatAFloatInTheWorldRoundsAway)
        {
            const Misc::WorldPosition place(-966934.37109375, 94475.6875, 8477.25);
            EXPECT_EQ(static_cast<float>(place.x()), -966934.375f);

            const SceneOrigin origin = SceneOrigin::nearest(place);
            ASSERT_EQ(origin.getWorld(), Misc::WorldPosition(-966656.0, 98304.0, 0.0));

            const osg::Vec3f about = origin.about(place);
            EXPECT_EQ(about, osg::Vec3f(-278.37109375f, -3828.3125f, 8477.25f));
            EXPECT_EQ(origin.inWorld(about), place);
        }

        /// **A world transform keeps its linear part as the floats a row takes and where it stands as doubles**,
        /// and about an origin its row is those floats beside the difference: a quarter turn scaled by two,
        /// standing at the place above.
        TEST(RtxSceneOriginTest, aTransformAboutTheOriginIsItsLinearPartBesideThePlaceLessTheOrigin)
        {
            const osg::Matrixd turned(0.0, 2.0, 0.0, 0.0, -2.0, 0.0, 0.0, 0.0, 0.0, 0.0, 2.0, 0.0, -966934.37109375,
                94475.6875, 8477.25, 1.0);
            const WorldTransform world(turned);
            EXPECT_EQ(world.getTrans(), Misc::WorldPosition(-966934.37109375, 94475.6875, 8477.25));
            EXPECT_EQ(world.linear(0, 1), 2.0f);
            EXPECT_EQ(world.linear(1, 0), -2.0f);
            EXPECT_EQ(world.linear(2, 2), 2.0f);
            EXPECT_EQ(world.linear(0, 0), 0.0f);
            EXPECT_EQ(world.toMatrix(), turned);
            EXPECT_EQ(WorldTransform().toMatrix(), osg::Matrixd::identity());

            const SceneOrigin origin = SceneOrigin::nearest(world.getTrans());
            const osg::Matrixf expected(0.0f, 2.0f, 0.0f, 0.0f, -2.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 2.0f, 0.0f,
                -278.37109375f, -3828.3125f, 8477.25f, 1.0f);
            EXPECT_EQ(origin.about(world), expected);
            EXPECT_EQ(origin.aboutWide(world), osg::Matrixd(expected));

            WorldTransform moved = world;
            EXPECT_EQ(moved, world);
            moved.setTrans(world.getTrans() + osg::Vec3d(0.0, 0.0, 1.0));
            EXPECT_NE(moved, world);
        }

        /// **A place and an origin moved together by whole tiles are the same place about it, to the bit**:
        /// what makes a far land's rows those of the same things stood by the world's own origin.
        /// **A field that repeats is read at the part of a tile past the whole ones under it**, below nought as
        /// above: 2.25 tiles are a quarter past two, -2.25 three quarters past the third before, and a whole
        /// number none. Under a ten-billionth short of a tile is a part no float tells from one.
        TEST(RtxSceneOriginTest, thePartOfATileIsWhatStandsPastTheWholeOnesUnderIt)
        {
            EXPECT_EQ(partOfTile(2.25), 0.25f);
            EXPECT_EQ(partOfTile(-2.25), 0.75f);
            EXPECT_EQ(partOfTile(-118.0), 0.0f);
            EXPECT_EQ(partOfTile(1048576.5), 0.5f);
            EXPECT_EQ(partOfTile(3.0 - 0x1p-34), 1.0f);
        }

        TEST(RtxSceneOriginTest, aWholeNumberOfTilesAwayIsTheSamePlaceAboutItsOrigin)
        {
            // Sixteenths, so the place a whole number of tiles away is a double to the bit.
            const Misc::WorldPosition place(1234.5625, -2345.6875, 321.5);
            const osg::Vec3d away(-118.0 * SceneOrigin::sTile, 12.0 * SceneOrigin::sTile, 0.0);

            const SceneOrigin near = SceneOrigin::nearest(place);
            const SceneOrigin far = SceneOrigin::nearest(place + away);
            ASSERT_EQ(near, SceneOrigin());
            ASSERT_EQ(far.getWorld(), Misc::WorldPosition(away));
            EXPECT_EQ(far.about(place + away), near.about(place));
        }
    }
}
