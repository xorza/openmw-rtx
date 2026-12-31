#include <cstddef>
#include <cstdint>

#include <gtest/gtest.h>

#include <apps/openmw/mwworld/navigatorsettings.hpp>
#include <apps/openmw_tests/settingscope.hpp>
#include <components/settings/values.hpp>

namespace MWWorld {
namespace {
/// **A mesh has room for a tile and a path for a place, whatever the settings say**: with room for no tile, a query
/// read past an empty list.
TEST(NavigatorSettingsTest, nothingIsGivenNoRoom) {
    const TestingOpenMW::SettingScope<std::int32_t> tiles(Settings::navigator().mMaxTilesNumber, 0);
    const TestingOpenMW::SettingScope<std::size_t> polygons(Settings::navigator().mMaxPolygonPathSize, 0);
    const TestingOpenMW::SettingScope<std::size_t> places(Settings::navigator().mMaxSmoothPathSize, 0);
    const Nav::Settings least = makeNavigatorSettings();
    EXPECT_EQ(least.mMaxTilesNumber, 1);
    EXPECT_EQ(least.mDetour.mMaxPolygonPathSize, 1u);
    EXPECT_EQ(least.mDetour.mMaxSmoothPathSize, 1u);

    // 4,096 polygons a tile take 12 of the 22 bits, and leave 1,024 tiles.
    const TestingOpenMW::SettingScope<std::int32_t> polygonsOfTile(Settings::navigator().mMaxPolygonsPerTile, 4096);
    Settings::navigator().mMaxTilesNumber.set(5000);
    EXPECT_EQ(makeNavigatorSettings().mMaxTilesNumber, 1024);
    Settings::navigator().mMaxTilesNumber.set(500);
    EXPECT_EQ(makeNavigatorSettings().mMaxTilesNumber, 500);
}
} // namespace
} // namespace MWWorld
