#include <array>
#include <filesystem>
#include <string_view>

#include <gtest/gtest.h>

#include <apps/components_tests/sourcetree/sourcetree.hpp>

/// What the library graph does not say of the navigator's own libraries.
namespace TestingOpenMW {
namespace {
const std::filesystem::path sNavigator = sourceRoot() / "components" / "nav";

const std::array sLineRules{
    /// **Each library under the navigator knows one of the engines it stands on** (`docs/navigator.md`), and the
    /// graph does not say so, as both come with what they link: physics is the scene's, Recast and Detour the
    /// tile's and the mesh's.
    LineRule{ .mName = "physicsReachesTheNavigatorThroughItsSceneAlone",
        .mPlaces = { sNavigator / "types", sNavigator / "tile", sNavigator / "store", sNavigator / "mesh",
            sNavigator / "navigator", sNavigator / "debugdraw" },
        .mMatch = [](std::string_view code) { return includeOfAny(code, { "<Bullet", "<LinearMath", "<btBullet" }); },
        .mExample = "#include <LinearMath/btVector3.h>",
        .mFix = "hand the scene the shape, and take triangles from it" },
    LineRule{ .mName = "recastIsTheTilesAndTheMeshsAlone",
        .mPlaces = { sNavigator / "types", sNavigator / "scene", sNavigator / "store", sNavigator / "navigator" },
        .mMatch = [](std::string_view code) { return includeOfAny(code, { "<Recast", "<Detour", "<DebugDraw" }); },
        .mExample = "#include <DetourNavMesh.h>",
        .mFix = "build the tile in `tile`, or ask it of the mesh in `mesh`" },
    /// The game reads the player's settings (`mwworld/navigatorsettings`), so a test and a tool set their own.
    LineRule{ .mName = "theNavigatorReadsNoSettingOfThePlayers",
        .mPlaces = { sNavigator },
        .mMatch = [](std::string_view code) { return includeOfAny(code, { "<components/settings/" }); },
        .mExample = "#include <components/settings/values.hpp>",
        .mFix = "take it as a member of `Nav::Settings`" },
};

struct NavLineRuleTest : SourceTreeFixture, ::testing::WithParamInterface<LineRule> {};

TEST_P(NavLineRuleTest, holdsAndEveryAllowanceIsMet) {
    expectHolds(GetParam());
}

INSTANTIATE_TEST_SUITE_P(NavSourceRules, NavLineRuleTest, ::testing::ValuesIn(sLineRules), nameOfRule);
} // namespace
} // namespace TestingOpenMW
