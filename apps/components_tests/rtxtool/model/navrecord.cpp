#include <sstream>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include <osg/Vec3f>

#include <apps/rtxtool/model/blockfile.hpp>
#include <apps/rtxtool/model/navrecord.hpp>
#include <apps/rtxtool/model/walk.hpp>

namespace RtxTool {
namespace {
const osg::Vec3f sSmall(10.0f, 10.0f, 20.0f);
const osg::Vec3f sPerson(29.5f, 28.5f, 66.5f);

EdgesAsked asked(
    const std::string& cell,
    const std::string& walker,
    const osg::Vec3f& half,
    std::vector<GridEdge> lost,
    std::vector<GridEdge> round = {}
) {
    return EdgesAsked{ .mCell = cell,
        .mWalker = walker,
        .mHalfExtents = half,
        .mAsked = 9,
        .mLost = std::move(lost),
        .mRound = std::move(round) };
}

/// Twice an edge or 256 more than it, whichever is longer: they meet at an edge of 256.
TEST(RtxNavRecordTest, aWayThatLeadsRoundIsNoDirectOne) {
    EXPECT_TRUE(isDirect(356.0f, 100.0f));
    EXPECT_FALSE(isDirect(357.0f, 100.0f));
    EXPECT_TRUE(isDirect(2000.0f, 1000.0f));
    EXPECT_FALSE(isDirect(2001.0f, 1000.0f));
}

TEST(RtxNavRecordTest, theRecordReadsBackAsItWasWritten) {
    const std::vector<EdgesAsked> edges{ asked("Balmora, Guild of Mages", "person", sPerson, { { 1, 2 }, { 3, 17 } }),
        asked("-3,-2", "smallest", sSmall, {}, { { 0, 4 } }) };
    const std::string text = describeEdges(edges);
    EXPECT_EQ(
        text,
        "[Balmora, Guild of Mages]\nwalker = person\nhalf = 29.5, 28.5, 66.5\nasked = 9\nlost = 1-2, 3-17\n"
        "[-3,-2]\nwalker = smallest\nhalf = 10, 10, 20\nasked = 9\nround = 0-4\n"
    );
    std::istringstream in(text);
    EXPECT_EQ(readEdges(BlockFile(in, "edges.cfg")), edges);

    const std::vector<WalkMet> walks{
        { .mName = "across", .mEnd = WalkEnd::Stuck, .mSeconds = 12.25f, .mOrigin = "over the mesh" }
    };
    std::istringstream met(describeWalks(walks));
    EXPECT_EQ(readWalksMet(BlockFile(met, "walks.cfg")), walks);
}

/// Worse is a way lost, or one that leads round now; an edge that was lost and leads round is better. A place or a
/// size the earlier run did not ask compares with nothing.
TEST(RtxNavRecordTest, onlyWhatAnsweredBetterBeforeIsWorse) {
    const std::vector<EdgesAsked> before{
        asked("a", "person", sPerson, { { 0, 1 }, { 1, 2 } }, { { 4, 5 } }),
        asked("a", "largest", sPerson, {}),
    };
    const std::vector<EdgesAsked> now{
        asked("a", "person", sPerson, { { 0, 1 }, { 2, 3 }, { 4, 5 } }, { { 1, 2 }, { 5, 6 } }),
        asked("a", "smallest", sSmall, { { 0, 1 } }),
        asked("b", "person", sPerson, { { 0, 1 } }),
    };
    EXPECT_EQ(
        findWorse(now, before),
        (std::vector<EdgeWorse>{ { "a", "person", { 2, 3 }, "had a way" }, { "a", "person", { 4, 5 }, "had a way" },
            { "a", "person", { 5, 6 }, "had a direct way" } })
    );
    EXPECT_TRUE(findWorse(before, before).empty());
}

/// Only a walker larger in every axis is held against a smaller one: a flat, wide one passes under what stops a person.
TEST(RtxNavRecordTest, aLargerWalkerPassesNowhereASmallerDoesNot) {
    const osg::Vec3f flat(40.0f, 40.0f, 15.0f);
    const std::vector<EdgesAsked> edges{
        asked("a", "smallest", sSmall, { { 0, 1 }, { 1, 2 } }),
        asked("a", "person", sPerson, { { 1, 2 }, { 7, 8 } }),
        asked("a", "largest", flat, {}),
        asked("b", "person", sPerson, {}),
    };
    EXPECT_EQ(findCrossed(edges), (std::vector<EdgeWorse>{ { "a", "smallest", { 0, 1 }, "open to person" } }));
}

TEST(RtxNavRecordTest, aLegIsWorseWhereItArrivedBefore) {
    const std::vector<WalkMet> before{ { "a", WalkEnd::Arrived, 3.0f, "" }, { "b", WalkEnd::Stuck, 3.0f, "" } };
    const std::vector<WalkMet> now{ { "a", WalkEnd::GaveUp, 4.25f, "" }, { "b", WalkEnd::OutOfTime, 180.0f, "" },
        { "c", WalkEnd::Stuck, 1.0f, "" } };
    EXPECT_EQ(findWorse(now, before), std::vector<std::string>{ "a: gave up after 4.2 s, and arrived before" });
}
} // namespace
} // namespace RtxTool
