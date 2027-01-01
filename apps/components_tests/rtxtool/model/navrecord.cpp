#include <sstream>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include <glm/vec3.hpp>

#include <apps/rtxtool/model/blockfile.hpp>
#include <apps/rtxtool/model/navrecord.hpp>
#include <apps/rtxtool/model/walk.hpp>

namespace RtxTool {
namespace {
const glm::vec3 sSmall(10.0f, 10.0f, 20.0f);
const glm::vec3 sPerson(29.5f, 28.5f, 66.5f);

EdgesAsked asked(
    const std::string& cell,
    const std::string& walker,
    const glm::vec3& half,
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

    const std::vector<EdgeNoted> worse{ { "Balmora, Guild of Mages", "smallest", { 3, 17 }, "open to person" } };
    EXPECT_EQ(
        describeNoted(worse), "[Balmora, Guild of Mages]\nwalker = smallest\nedge = 3-17\nwhy = open to person\n"
    );
    std::istringstream crossed(describeNoted(worse));
    EXPECT_EQ(readNoted(BlockFile(crossed, "crossed.cfg")), worse);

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
        (std::vector<EdgeNoted>{ { "a", "person", { 2, 3 }, "had a way" }, { "a", "person", { 4, 5 }, "had a way" },
            { "a", "person", { 5, 6 }, "had a direct way" } })
    );
    EXPECT_TRUE(findWorse(before, before).empty());
    EXPECT_EQ(findBetter(now, before), (std::vector<EdgeNoted>{ { "a", "person", { 1, 2 }, "has a way now" } }))
        << "the edge led round now, and had no way";
    EXPECT_EQ(
        findBetter(before, now),
        (std::vector<EdgeNoted>{ { "a", "person", { 2, 3 }, "has a way now" },
            { "a", "person", { 4, 5 }, "has a way now" }, { "a", "person", { 5, 6 }, "has a direct way now" } })
    );
}

/// Only a walker larger in every axis is held against a smaller one: a flat, wide one passes under what stops a person.
TEST(RtxNavRecordTest, aLargerWalkerPassesNowhereASmallerDoesNot) {
    const glm::vec3 flat(40.0f, 40.0f, 15.0f);
    const std::vector<EdgesAsked> edges{
        asked("a", "smallest", sSmall, { { 0, 1 }, { 1, 2 } }),
        asked("a", "person", sPerson, { { 1, 2 }, { 7, 8 } }),
        asked("a", "largest", flat, {}),
        asked("b", "person", sPerson, {}),
    };
    EXPECT_EQ(findCrossed(edges), (std::vector<EdgeNoted>{ { "a", "smallest", { 0, 1 }, "open to person" } }));
}

/// By the cell's name, and a cell's own answers in the order they were asked: the sizes stand smallest first.
TEST(RtxNavRecordTest, thePartsOfARunMakeOneRecordInAnyOrder) {
    const EdgesRecord first{ .mEdges
        = { asked("b", "smallest", sSmall, { { 0, 1 } }), asked("b", "person", sPerson, {}) },
        .mCrossed
        = { { "b", "smallest", { 0, 1 }, "open to person" }, { "b", "smallest", { 0, 1 }, "open to largest" } } };
    const EdgesRecord second{ .mEdges = { asked("c", "person", sPerson, {}), asked("a", "person", sPerson, {}) },
        .mCrossed = { { "a", "person", { 4, 5 }, "open to largest" } } };
    const std::vector<EdgesAsked> edges{ second.mEdges[1], first.mEdges[0], first.mEdges[1], second.mEdges[0] };
    const std::vector<EdgeNoted> crossed{ second.mCrossed[0], first.mCrossed[0], first.mCrossed[1] };
    for (const EdgesRecord& whole : { joinEdges({ first, second }), joinEdges({ second, first }) }) {
        EXPECT_EQ(whole.mEdges, edges);
        EXPECT_EQ(whole.mCrossed, crossed);
    }
    EXPECT_TRUE(joinEdges({}).mEdges.empty());
}

TEST(RtxNavRecordTest, aLegIsWorseWhereItArrivedBefore) {
    const std::vector<WalkMet> before{ { "a", WalkEnd::Arrived, 3.0f, "" }, { "b", WalkEnd::Stuck, 3.0f, "" } };
    const std::vector<WalkMet> now{ { "a", WalkEnd::GaveUp, 4.25f, "" }, { "b", WalkEnd::OutOfTime, 180.0f, "" },
        { "c", WalkEnd::Stuck, 1.0f, "" } };
    EXPECT_EQ(findWorse(now, before), std::vector<std::string>{ "a: gave up after 4.2 s, and arrived before" });
    EXPECT_TRUE(findBetter(now, before).empty());
    EXPECT_EQ(findBetter(before, now), std::vector<std::string>{ "a: arrived after 3.0 s, and gave up before" });
    EXPECT_EQ(summarizeWalks(before), "1 of 2 legs arrived\n");
    EXPECT_EQ(summarizeWalks({}), "0 of 0 legs arrived\n");
}
} // namespace
} // namespace RtxTool
