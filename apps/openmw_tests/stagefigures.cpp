#include <cstddef>
#include <optional>
#include <span>
#include <string>

#include <gtest/gtest.h>

#include <osg/Stats>
#include <osg/ref_ptr>

#include <apps/openmw/stagefigures.hpp>
#include <components/debug/longeststage.hpp>
#include <components/testing/figureof.hpp>
#include <components/vitals/board.hpp>

namespace OMW {
namespace {
using TestingOpenMW::figureOf;

/// **A stage's time adds to its own figure, and no other number does**: where it began and ended are for the overlay,
/// which keeps what it is told only while it is shown. The longest of the update's stages is the one named, and one
/// that runs beside the frame never is.
TEST(StageFiguresTest, aStagesTimeReachesItsFigureAndNoOtherNumberDoes) {
    Vitals::Board board{ std::span<std::byte>() };
    Debug::LongestStage longest;
    const osg::ref_ptr<osg::Stats> overlay = new osg::Stats("overlay", 10);
    StageFigures stages(board, longest, *overlay);
    EXPECT_TRUE(stages.collectStats("engine")) << "with no overlay";
    EXPECT_FALSE(stages.collectStats("resource"));

    EXPECT_EQ(longest.take(), std::nullopt);
    stages.setAttribute(1, "world_time_begin", 100.0);
    stages.setAttribute(1, "world_time_taken", 0.25);
    stages.setAttribute(1, "world_time_end", 100.25);
    stages.setAttribute(1, "mechanics_time_taken", 0.125);
    stages.setAttribute(1, "lua_time_taken", 2.0);
    stages.setAttribute(1, "WorkQueue", 7.0);
    EXPECT_EQ(figureOf(board, "stage: world"), 0.25);
    EXPECT_EQ(figureOf(board, "stage: mechanics"), 0.125);
    EXPECT_EQ(figureOf(board, "stage: Lua"), 2.0);
    EXPECT_EQ(figureOf(board, "stage: physics"), 0.0);

    const std::optional<Debug::Stage> named = longest.take();
    ASSERT_TRUE(named.has_value());
    EXPECT_EQ(named->mName, "world");
    EXPECT_EQ(named->mMs, 250.0);
    EXPECT_EQ(longest.take(), std::nullopt) << "taken";

    double kept = 0.0;
    EXPECT_FALSE(overlay->getAttribute(1, "world_time_taken", kept)) << "not shown";

    overlay->collectStats("engine", true);
    stages.setAttribute(2, "world_time_taken", 0.5);
    EXPECT_EQ(figureOf(board, "stage: world"), 0.75);
    ASSERT_TRUE(overlay->getAttribute(2, "world_time_taken", kept));
    EXPECT_EQ(kept, 0.5);
}
} // namespace
} // namespace OMW
