#include <cstdint>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include <glm/vec3.hpp>

#include <apps/rtxtool/model/blockfile.hpp>
#include <apps/rtxtool/model/walk.hpp>

namespace RtxTool {
namespace {
WalkList readText(const std::string& text) {
    std::istringstream in(text);
    return readWalks(BlockFile(in, "walks.cfg"));
}

std::string refusalOf(const std::string& text) {
    try {
        readText(text);
    } catch (const std::runtime_error& refused) {
        return refused.what();
    }
    return {};
}

/// **A walk ends where its walker stops meaning to get there, or gets nowhere for ten seconds.** Steps of a second:
/// 60 units a step leaves the 64 about the last place every other step, so it is never stuck; once it stands still,
/// the tenth second is the one that says so, and a push of 65 units on the ninth starts the count again.
TEST(RtxWalkTest, aWalkIsStuckOnceItGetsNowhere) {
    const glm::vec3 far(9000.0f, 0.0f, 0.0f);
    WalkWatch watch(glm::vec3(), far, 100.0f);
    for (std::int32_t second = 1; second <= 30; ++second) {
        const glm::vec3 at(60.0f * static_cast<float>(second), 0.0f, 0.0f);
        ASSERT_EQ(watch.step(at, Travel::OnAWay, 1.0f), WalkEnd::Walking) << second;
    }
    EXPECT_EQ(watch.getSeconds(), 30.0f);

    WalkWatch still(glm::vec3(5.0f, 0.0f, 0.0f), far, 100.0f);
    for (std::int32_t second = 1; second <= 9; ++second) {
        ASSERT_EQ(still.step(glm::vec3(69.0f, 0.0f, 0.0f), Travel::OnAWay, 1.0f), WalkEnd::Walking) << second;
    }
    EXPECT_EQ(still.step(glm::vec3(70.0f, 0.0f, 0.0f), Travel::OnAWay, 1.0f), WalkEnd::Walking)
        << "65 from where it set out";
    for (std::int32_t second = 1; second <= 9; ++second) {
        ASSERT_EQ(still.step(glm::vec3(70.0f, 0.0f, 0.0f), Travel::OnAWay, 1.0f), WalkEnd::Walking) << second;
    }
    EXPECT_EQ(still.step(glm::vec3(70.0f, 0.0f, 0.0f), Travel::OnAWay, 1.0f), WalkEnd::Stuck);
}

/// One that travels no more has arrived within its reach of the goal, 100 along the ground here whatever the height,
/// and given up past it. One that only goes round in circles is let go of at three minutes.
TEST(RtxWalkTest, aWalkerThatStopsHasArrivedOrGivenUp) {
    const glm::vec3 goal(1000.0f, 0.0f, 0.0f);
    EXPECT_EQ(
        WalkWatch(glm::vec3(), goal, 100.0f).step(glm::vec3(1060.0f, 80.0f, 500.0f), Travel::Over, 1.0f),
        WalkEnd::Arrived
    ) << "60 and 80 are 100";
    EXPECT_EQ(
        WalkWatch(glm::vec3(), goal, 100.0f).step(glm::vec3(1061.0f, 80.0f, 0.0f), Travel::Over, 1.0f), WalkEnd::GaveUp
    );

    WalkWatch round(glm::vec3(), goal, 100.0f);
    for (std::int32_t second = 1; second < 180; ++second) {
        const glm::vec3 at(second % 2 == 0 ? 0.0f : 200.0f, 0.0f, 0.0f);
        ASSERT_EQ(round.step(at, Travel::OnAWay, 1.0f), WalkEnd::Walking) << second;
    }
    EXPECT_EQ(round.step(glm::vec3(), Travel::OnAWay, 1.0f), WalkEnd::OutOfTime);
}

/// **A walk the navigator has no way for ends after ten seconds without one**, however far it got, unless its walker
/// arrives or stands still for ten before. A way found on the ninth starts the count again.
TEST(RtxWalkTest, aWalkWithoutAWayIsLetGoOf) {
    const glm::vec3 goal(9000.0f, 0.0f, 0.0f);
    WalkWatch watch(glm::vec3(), goal, 100.0f);
    const auto stepOf = [&watch](const std::int32_t second, const Travel travel) {
        return watch.step(glm::vec3(100.0f * static_cast<float>(second), 0.0f, 0.0f), travel, 1.0f);
    };
    for (std::int32_t second = 1; second <= 9; ++second) {
        ASSERT_EQ(stepOf(second, Travel::WithoutAWay), WalkEnd::Walking) << second;
    }
    ASSERT_EQ(stepOf(10, Travel::OnAWay), WalkEnd::Walking);
    for (std::int32_t second = 11; second <= 19; ++second) {
        ASSERT_EQ(stepOf(second, Travel::WithoutAWay), WalkEnd::Walking) << second;
    }
    EXPECT_EQ(stepOf(20, Travel::WithoutAWay), WalkEnd::NoWay);

    EXPECT_EQ(WalkWatch(goal, goal, 100.0f).step(goal, Travel::Over, 1.0f), WalkEnd::Arrived);

    WalkWatch still(glm::vec3(), goal, 100.0f);
    ASSERT_EQ(still.step(glm::vec3(), Travel::OnAWay, 9.0f), WalkEnd::Walking);
    EXPECT_EQ(still.step(glm::vec3(), Travel::WithoutAWay, 1.0f), WalkEnd::NoWay) << "it stands for want of a way";
}

/// A walk is written as a section the list reads back to the bit, what came of it a comment over its fields.
TEST(RtxWalkTest, aWalkIsWrittenAsItsFileReadsIt) {
    const Walk walk{ .mName = "balmora-guar",
        .mCell = CellAddress::exterior(-3, -2),
        .mWalker = "guar",
        .mFrom = glm::vec3(-22528.1f, 0.5f, 100.0f),
        .mTo = glm::vec3(1.0f, 2.0f, 3.0f) };
    const std::string text = describeWalk(walk, "arrived after 3.0 s");
    EXPECT_EQ(
        text,
        "[balmora-guar]\n# arrived after 3.0 s\ncell = -3,-2\nwalker = guar\nfrom = -22528.1, 0.5, 100\nto = 1, 2, 3\n"
    );

    Walk spaced = walk;
    spaced.mName = "shrine-rat ";
    spaced.mCell = CellAddress::interior("Shrine ");
    spaced.mWalker = "rat ";
    EXPECT_EQ(readText(describeWalk(spaced, "on its way")).mWalks, std::vector<Walk>{ spaced });

    const WalkList list
        = readText(text + "[a room]\ncell = Addamasartus\n[plain]\ncell = 1,2\nfrom = 0,0,0\nto = 1,1,1\n");
    ASSERT_EQ(list.mWalks.size(), 2u);
    EXPECT_EQ(list.mWalks[0], walk);
    EXPECT_EQ(list.mWalks[1].mWalker, "person") << "who walks where nobody is named";
    EXPECT_EQ(list.mCells, std::vector<CellAddress>{ CellAddress("Addamasartus") });
}

TEST(RtxWalkTest, aSectionThatIsNoWalkIsRefused) {
    EXPECT_EQ(refusalOf("[a]\nwalker = person\n"), "walks.cfg:1: walk \"a\" names no cell");
    EXPECT_EQ(
        refusalOf("[a]\ncell = b\nto = 1,2,3\n"), "walks.cfg:1: walk \"a\" names one end of a leg and not the other"
    );
    EXPECT_EQ(refusalOf("[a]\ncell = b\nwalker = guar\n"), "walks.cfg:1: walk \"a\" names a walker and no leg for it");
    EXPECT_EQ(refusalOf("[a]\ncell = b\nsped = 1\n"), "walks.cfg:3: a walk has no field called \"sped\"");
    EXPECT_EQ(
        refusalOf("[a]\ncell = b\n[a]\ncell = c\n"),
        "walks.cfg:3: a second walk called \"a\", which line 1 already defines"
    );
}

/// The largest of a place is another creature in another, so no file names one.
TEST(RtxWalkTest, aSizeIsNamedAsItIsWritten) {
    for (const WalkerSize size : { WalkerSize::Smallest, WalkerSize::Person, WalkerSize::Largest }) {
        EXPECT_EQ(walkerNamed(nameOf(size)), size);
    }
    EXPECT_EQ(walkerNamed(nameOf(WalkerSize::LargestHere)), std::nullopt);
    EXPECT_EQ(walkerNamed("guar"), std::nullopt);
    for (const WalkEnd end :
        { WalkEnd::Walking, WalkEnd::Arrived, WalkEnd::GaveUp, WalkEnd::Stuck, WalkEnd::OutOfTime, WalkEnd::NoWay }) {
        EXPECT_EQ(walkEndNamed(nameOf(end)), end);
    }
}
} // namespace
} // namespace RtxTool
