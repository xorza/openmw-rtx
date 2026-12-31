#include <tuple>
#include <vector>

#include <gtest/gtest.h>

#include <components/loadinglistener/loadinglistener.hpp>
#include <components/loadinglistener/sequencestack.hpp>
#include <components/testing/death.hpp>

namespace Loading {
namespace {
std::vector<Stage> weights(const std::vector<float>& of) {
    std::vector<Stage> stages;
    stages.reserve(of.size());
    for (const float weight : of) {
        stages.push_back(Stage{ .mLabel = {}, .mWeight = weight });
    }
    return stages;
}

/// Every place below is a sum of powers of two, so it is exact in a float. A range of `n` is `n + 1` parts, the last
/// of them the load's own end.
TEST(SequenceStackTest, aLoadFillsTheBarAndTheNextStartsItOver) {
    SequenceStack loads;
    EXPECT_FALSE(loads.isOpen());

    loads.setRange(1);
    loads.setProgress(1);
    EXPECT_EQ(loads.getPlace(), 0.f) << "no load is open";

    loads.open();
    loads.setRange(3);
    loads.increaseProgress(1);
    EXPECT_EQ(loads.getPlace(), 0.25f);
    loads.increaseProgress(7);
    EXPECT_EQ(loads.getPlace(), 0.75f) << "held to the range";
    loads.setRange(3);
    loads.setProgress(1);
    EXPECT_EQ(loads.getPlace(), 0.75f) << "a second range moves nothing back";
    loads.setProgress(3);
    EXPECT_EQ(loads.getPlace(), 0.75f);
    EXPECT_TRUE(loads.close());
    EXPECT_EQ(loads.getPlace(), 1.f);

    loads.open();
    EXPECT_EQ(loads.getPlace(), 0.f);
    EXPECT_TRUE(loads.close());
}

/// 1, 0, 2 and 1 of 4: the stages begin at 0, 1/4, 1/4 and 3/4.
TEST(SequenceStackTest, stagesDivideTheBarByTheirWeights) {
    SequenceStack loads;
    loads.open();
    loads.setStages(weights({ 1.f, 0.f, 2.f, 1.f }));
    loads.setRange(1);
    loads.setProgress(1);
    EXPECT_EQ(loads.getPlace(), 0.f) << "no stage was begun";

    loads.startStage();
    loads.setRange(1);
    loads.setProgress(1);
    EXPECT_EQ(loads.getPlace(), 0.125f) << "half of a quarter";

    loads.startStage();
    EXPECT_EQ(loads.getPlace(), 0.25f);
    loads.setRange(1);
    loads.setProgress(1);
    EXPECT_EQ(loads.getPlace(), 0.25f) << "a stage that weighs nothing";

    loads.startStage();
    loads.setRange(3);
    loads.setProgress(1);
    EXPECT_EQ(loads.getPlace(), 0.375f) << "1/4 + 1/4 of 1/2";

    loads.startStage();
    EXPECT_EQ(loads.getPlace(), 0.75f);
    loads.startStage();
    EXPECT_EQ(loads.getPlace(), 0.75f) << "past the last there is none";
    loads.setRange(1);
    loads.setProgress(1);
    EXPECT_EQ(loads.getPlace(), 0.875f);
    EXPECT_TRUE(loads.close());

    loads.open();
    loads.setStages(weights({ 0.f, 0.f }));
    loads.startStage();
    loads.setRange(1);
    loads.setProgress(1);
    EXPECT_EQ(loads.getPlace(), 0.5f) << "no weight at all divides nothing";
}

/// The second half of the bar is a load of its own, of 1 and 3 parts in 4: 1/2, 5/8 and 1.
TEST(SequenceStackTest, aLoadInsideAStageDividesThatStageAlone) {
    SequenceStack loads;
    loads.open();
    loads.setStages(weights({ 1.f, 1.f }));
    loads.startStage();
    loads.startStage();
    EXPECT_EQ(loads.getPlace(), 0.5f);

    loads.open();
    loads.setStages(weights({ 1.f, 3.f }));
    loads.startStage();
    EXPECT_EQ(loads.getPlace(), 0.5f);
    loads.startStage();
    EXPECT_EQ(loads.getPlace(), 0.625f);
    loads.setRange(1);
    loads.setProgress(1);
    EXPECT_EQ(loads.getPlace(), 0.8125f) << "5/8 + half of 3/8";
    EXPECT_FALSE(loads.close());
    EXPECT_EQ(loads.getPlace(), 1.f);
    EXPECT_TRUE(loads.close());
}

/// The outer load is at 4 of 8 when the inner one takes the rest of its stage, and reports in its own range after.
TEST(SequenceStackTest, aLoadLeavesItsParentsPlaceAsItWas) {
    SequenceStack loads;
    loads.open();
    loads.setStages(weights({ 1.f, 1.f }));
    loads.startStage();
    loads.setItems(2, ItemBar::PerItem);
    loads.startItem(7);
    loads.setProgress(4);
    EXPECT_EQ(loads.getPlace(), 0.25f) << "half of a half";

    loads.open();
    EXPECT_EQ(loads.getItems().mCount, 0u);
    loads.setRange(1);
    EXPECT_EQ(loads.getPlace(), 0.25f);
    loads.setProgress(1);
    EXPECT_EQ(loads.getPlace(), 0.375f) << "half of what is left of the stage";
    EXPECT_FALSE(loads.close());
    EXPECT_EQ(loads.getPlace(), 0.5f);

    EXPECT_EQ(loads.getItems().mStarted, 1u);
    EXPECT_EQ(loads.getItems().mCount, 2u);
    loads.increaseProgress(1);
    EXPECT_EQ(loads.getPlace(), 0.5f) << "5 of 8 of the first half is behind the bar";
    loads.startStage();
    loads.setRange(1);
    loads.setProgress(1);
    EXPECT_EQ(loads.getPlace(), 0.75f);
}

/// Four items over the bar are a quarter each, where an item a bar holds at the fullest one was.
TEST(SequenceStackTest, itemsShareABarOrFillItOver) {
    SequenceStack loads;
    loads.open();
    loads.setItems(4, ItemBar::Shared);
    loads.startItem(1);
    loads.setProgress(1);
    EXPECT_EQ(loads.getPlace(), 0.125f);
    loads.startItem(1);
    EXPECT_EQ(loads.getPlace(), 0.25f);
    loads.startItem(1);
    loads.startItem(1);
    loads.startItem(1);
    loads.setProgress(1);
    EXPECT_EQ(loads.getPlace(), 0.875f) << "a fifth of four counts as the last";
    EXPECT_TRUE(loads.close());

    loads.open();
    loads.setItems(4, ItemBar::PerItem);
    loads.startItem(1);
    loads.setProgress(1);
    EXPECT_EQ(loads.getPlace(), 0.5f);
    loads.startItem(1);
    EXPECT_EQ(loads.getPlace(), 0.5f);
}

TEST(SequenceStackTest, theLabelIsTheInnermostStagesThatHasOne) {
    SequenceStack loads;
    loads.setStages({ Stage{ .mLabel = "no load's" } });
    loads.startStage();
    EXPECT_EQ(loads.getStageLabel(), "") << "no load is open";
    loads.open();
    EXPECT_EQ(loads.getStageLabel(), "");
    loads.setStages({ Stage{ .mLabel = "outer" } });
    EXPECT_EQ(loads.getStageLabel(), "") << "none was begun";
    loads.startStage();
    loads.open();
    EXPECT_EQ(loads.getStageLabel(), "outer");
    loads.setStages({ Stage{ .mLabel = "inner" }, Stage{} });
    loads.startStage();
    EXPECT_EQ(loads.getStageLabel(), "inner");
    loads.startStage();
    EXPECT_EQ(loads.getStageLabel(), "outer") << "a stage with no label";
}

TEST(SequenceStackTest, onlyAnOpenLoadEnds) {
    SequenceStack loads;
    TestingOpenMW::expectAssertDies([&] { std::ignore = loads.close(); }, "a load ended that was not open");
}
} // namespace
} // namespace Loading
