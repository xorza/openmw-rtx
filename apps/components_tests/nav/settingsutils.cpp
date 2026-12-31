
#include <gtest/gtest.h>

#include <components/nav/tile/settingsutils.hpp>

namespace {
using namespace testing;
using namespace Nav;

struct DetourNavigatorGetTilePositionTest : Test {
    BuildSettings mSettings;

    DetourNavigatorGetTilePositionTest() {
        mSettings.mCellSize = 0.5;
        mSettings.mTileSize = 64;
    }
};

TEST_F(DetourNavigatorGetTilePositionTest, for_zero_coordinates_should_return_zero_tile_position) {
    EXPECT_EQ(getTilePosition(mSettings, osg::Vec3f(0, 0, 0)), TilePosition(0, 0));
}

TEST_F(DetourNavigatorGetTilePositionTest, tile_size_should_be_multiplied_by_cell_size) {
    EXPECT_EQ(getTilePosition(mSettings, osg::Vec3f(32, 0, 0)), TilePosition(1, 0));
}

TEST_F(DetourNavigatorGetTilePositionTest, tile_position_calculates_by_floor) {
    EXPECT_EQ(getTilePosition(mSettings, osg::Vec3f(31, 0, 0)), TilePosition(0, 0));
}

TEST_F(DetourNavigatorGetTilePositionTest, tile_position_depends_on_x_and_z_coordinates) {
    EXPECT_EQ(getTilePosition(mSettings, osg::Vec3f(32, 64, 128)), TilePosition(1, 4));
}

TEST_F(DetourNavigatorGetTilePositionTest, tile_position_works_for_negative_coordinates) {
    EXPECT_EQ(getTilePosition(mSettings, osg::Vec3f(-31, 0, -32)), TilePosition(-1, -1));
}

/// 64 cells of 0.5 are 32 to a side and 16 of border 8, at half a unit of Recast's to one of the game's.
TEST(NavSettingsUtilsTest, aTilesBoxIsItsSideAndItsBorderFromItsCorner) {
    BuildSettings settings;
    settings.mCellSize = 0.5f;
    settings.mTileSize = 64;
    settings.mBorderSize = 16;
    settings.mRecastScaleFactor = 0.5f;
    EXPECT_EQ(
        makeTileBoxWithBorder(settings), (TileBounds{ .mMin = osg::Vec2f(-16, -16), .mMax = osg::Vec2f(80, 80) })
    );
}
} // namespace
