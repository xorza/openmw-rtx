#include <sstream>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include <apps/rtxtool/model/blockfile.hpp>
#include <apps/rtxtool/model/navbuild.hpp>

namespace RtxTool {
namespace {
TEST(RtxNavBuildTest, theMeshesReadBackAsTheyWereWritten) {
    const std::vector<PlaceMeshes> places{ { "Balmora, Guild of Mages", { 1, 0xfedcba9876543210 } }, { "-3,-2", {} } };
    const std::string text = describeMeshes(places);
    EXPECT_EQ(text, "[Balmora, Guild of Mages]\nmeshes = 0000000000000001, fedcba9876543210\n[-3,-2]\n");
    std::istringstream in(text);
    EXPECT_EQ(readMeshes(BlockFile(in, "meshes.cfg")), places);
}

/// The content has cells whose names end in a space. Read back without it, one was gone and another new.
TEST(RtxNavBuildTest, aPlaceWhoseNameEndsInASpaceIsHeldAgainstItself) {
    const std::vector<PlaceMeshes> places{ { "Shrine ", { 1, 2 } } };
    std::istringstream in(describeMeshes(places));
    EXPECT_TRUE(findMoved(places, readMeshes(BlockFile(in, "meshes.cfg"))).empty());
}

/// Equal meshes may stand twice in a place, and each is held against one; a place on one side alone moved whole.
TEST(RtxNavBuildTest, aMeshMovedIsOneThePlaceHadNot) {
    const std::vector<PlaceMeshes> before{ { "a", { 1, 2, 2, 3 } }, { "b", { 4 } }, { "gone", { 5, 6 } },
        { "empty", {} } };
    const std::vector<PlaceMeshes> now{ { "new", { 7 } }, { "b", { 4 } }, { "a", { 1, 2, 3, 9 } }, { "empty", {} } };
    EXPECT_EQ(findMoved(now, before), (std::vector<PlaceMoved>{ { "a", 1, 4 }, { "gone", 2, 2 }, { "new", 1, 1 } }));
    EXPECT_EQ(findMoved(before, now), findMoved(now, before));
    EXPECT_TRUE(findMoved(now, now).empty());

    const std::vector<PlaceMeshes> fewer{ { "b", {} } };
    const std::vector<PlaceMeshes> one{ { "b", { 4 } } };
    EXPECT_EQ(findMoved(fewer, one), (std::vector<PlaceMoved>{ { "b", 1, 1 } }));
}
} // namespace
} // namespace RtxTool
