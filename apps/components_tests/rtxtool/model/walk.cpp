#include <cstdint>
#include <sstream>
#include <string>

#include <gtest/gtest.h>

#include <osg/Vec3f>

#include <apps/rtxtool/model/blockfile.hpp>
#include <apps/rtxtool/model/walk.hpp>
#include <components/misc/worldposition.hpp>

namespace RtxTool {
namespace {
/// **A walk ends where its walker stops meaning to get there, or gets nowhere for ten seconds.** Steps of a second:
/// 60 units a step leaves the 64 about the last place every other step, so it is never stuck; once it stands still,
/// the tenth second is the one that says so, and a push of 65 units on the ninth starts the count again.
TEST(RtxWalkTest, aWalkEndsInArrivalOrWhereItGetsNowhere) {
    WalkWatch watch(osg::Vec3f(0.0f, 0.0f, 0.0f));
    for (std::int32_t second = 1; second <= 30; ++second) {
        const osg::Vec3f at(60.0f * static_cast<float>(second), 0.0f, 0.0f);
        ASSERT_EQ(watch.step(at, true, 1.0f), WalkEnd::Walking) << second;
    }
    EXPECT_EQ(watch.getSeconds(), 30.0f);
    EXPECT_EQ(watch.step(osg::Vec3f(1800.0f, 0.0f, 0.0f), false, 1.0f), WalkEnd::Arrived);

    WalkWatch still(osg::Vec3f(5.0f, 0.0f, 0.0f));
    for (std::int32_t second = 1; second <= 9; ++second) {
        ASSERT_EQ(still.step(osg::Vec3f(69.0f, 0.0f, 0.0f), true, 1.0f), WalkEnd::Walking) << second;
    }
    EXPECT_EQ(still.step(osg::Vec3f(70.0f, 0.0f, 0.0f), true, 1.0f), WalkEnd::Walking) << "65 from where it set out";
    for (std::int32_t second = 1; second <= 9; ++second) {
        ASSERT_EQ(still.step(osg::Vec3f(70.0f, 0.0f, 0.0f), true, 1.0f), WalkEnd::Walking) << second;
    }
    EXPECT_EQ(still.step(osg::Vec3f(70.0f, 0.0f, 0.0f), true, 1.0f), WalkEnd::Stuck);
}

/// A walk is written as a section the block file reads back to the bit, what came of it a comment over its fields.
TEST(RtxWalkTest, aWalkIsWrittenAsItsFileReadsIt) {
    const std::string text = describeWalk(
        Walk{ .mCell = CellAddress::exterior(-3, -2),
            .mWalker = "guar",
            .mFrom = osg::Vec3f(-22528.1f, 0.5f, 100.0f),
            .mTo = osg::Vec3f(1.0f, 2.0f, 3.0f) },
        "balmora", "arrived in 3.0 s"
    );
    EXPECT_EQ(
        text, "[balmora]\n# arrived in 3.0 s\ncell = -3,-2\nwalker = guar\nfrom = -22528.1, 0.5, 100\nto = 1, 2, 3\n"
    );

    std::istringstream in(text);
    const BlockFile file(in, "walks");
    ASSERT_EQ(file.getBlocks().size(), 1u);
    const Block& block = file.getBlocks()[0];
    EXPECT_EQ(block.mName, "balmora");
    ASSERT_EQ(block.mFields.size(), 4u);
    EXPECT_EQ(block.mFields[1].mValue, "guar");
    EXPECT_EQ(file.point(block.mFields[2]).narrowed(), osg::Vec3f(-22528.1f, 0.5f, 100.0f));
}
} // namespace
} // namespace RtxTool
