#include <gtest/gtest.h>

#include <apps/rtxtool/model/clockturn.hpp>

namespace RtxTool {
namespace {
/// On the game's own thirty to one, and on eleven, whose powers a division has to give back as exactly: each step is a
/// factor of two, up to ×1024 and down to ×1/8, where a step more stays.
TEST(RtxClockTurnTest, aScaleStepsByPowersOfTheGamesOwnAndStopsAtBothBounds) {
    for (const float own : { 30.0f, 11.0f }) {
        SCOPED_TRACE(own);
        EXPECT_EQ(steppedScale(own, own, 1), own * 2.0f);
        EXPECT_EQ(steppedScale(own, own, -1), own * 0.5f);
        EXPECT_EQ(steppedScale(own, own * 4.0f, 2), own * 16.0f);

        EXPECT_EQ(steppedScale(own, own * 512.0f, 1), own * 1024.0f);
        EXPECT_EQ(steppedScale(own, own * 1024.0f, 1), own * 1024.0f);
        EXPECT_EQ(steppedScale(own, own * 0.25f, -1), own * 0.125f);
        EXPECT_EQ(steppedScale(own, own * 0.125f, -1), own * 0.125f);
    }
}

/// One the console set between two powers goes to the power on the side asked for: ×1.5 to ×2 and to ×1, ×0.7 to ×1 and
/// to ×0.5. One past a bound comes back to it, either way.
TEST(RtxClockTurnTest, aScaleBetweenTwoPowersStepsToTheOneOnTheSideAskedFor) {
    EXPECT_EQ(steppedScale(30.0f, 45.0f, 1), 60.0f);
    EXPECT_EQ(steppedScale(30.0f, 45.0f, -1), 30.0f);
    EXPECT_EQ(steppedScale(30.0f, 21.0f, 1), 30.0f);
    EXPECT_EQ(steppedScale(30.0f, 21.0f, -1), 15.0f);

    EXPECT_EQ(steppedScale(30.0f, 30.0f * 5000.0f, -1), 30.0f * 1024.0f);
    EXPECT_EQ(steppedScale(30.0f, 0.01f, 1), 3.75f);
}

/// Hours run over a midnight either way and take the day with them: 23.5 and an hour on is half past midnight of the
/// next day, and an hour back from there is 23.5 again. Back past day 0's midnight they stop on it.
TEST(RtxClockTurnTest, hoursRunOverMidnightBothWaysAndStopAtTheFirst) {
    EXPECT_EQ(turnedHours(23.5, 1.0, 0), 24.5);
    EXPECT_EQ(turnedHours(24.5, -1.0, 0), 23.5);
    EXPECT_EQ(turnedHours(0.5, -1.0, 0), 0.0);
    EXPECT_EQ(turnedHours(0.0, -1.0, 0), 0.0);
}

/// Days keep the hour: day 2 at 13:30, 61.5 hours in, is 85.5 a day on and 37.5 a day back. From day 0 a day back is
/// day 0, at the hour it stood at.
TEST(RtxClockTurnTest, daysKeepTheHourAndStopAtTheFirst) {
    EXPECT_EQ(turnedHours(61.5, 0.0, 1), 85.5);
    EXPECT_EQ(turnedHours(61.5, 0.0, -1), 37.5);
    EXPECT_EQ(turnedHours(13.5, 0.0, -1), 13.5);
    EXPECT_EQ(turnedHours(37.5, 0.0, -5), 13.5);
    EXPECT_EQ(turnedHours(23.5, 1.0, -1), 0.5) << "the hours first, then the day";
}
} // namespace
} // namespace RtxTool
