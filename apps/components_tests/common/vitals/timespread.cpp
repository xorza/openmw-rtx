#include <chrono>
#include <cstdint>

#include <gtest/gtest.h>

#include <components/common/vitals/timespread.hpp>

namespace Common {
namespace {
using std::chrono::nanoseconds;

/// **Sixteen steps to a doubling**: 1024 ns to 2048 lie in steps of 64, 2048 to 4096 in steps of 128, and so on. Under
/// the first all are one, and past the last too.
TEST(TimeSpreadTest, aTimeFallsIntoASixteenthOfItsDoubling) {
    EXPECT_EQ(TimeSpread::stepOf(nanoseconds(-5)), 0u);
    EXPECT_EQ(TimeSpread::stepOf(nanoseconds(0)), 0u);
    EXPECT_EQ(TimeSpread::stepOf(nanoseconds(1024)), 0u);
    EXPECT_EQ(TimeSpread::stepOf(nanoseconds(1087)), 0u) << "1024 + 63";
    EXPECT_EQ(TimeSpread::stepOf(nanoseconds(1088)), 1u);
    EXPECT_EQ(TimeSpread::stepOf(nanoseconds(2047)), 15u);
    EXPECT_EQ(TimeSpread::stepOf(nanoseconds(2048)), 16u);
    EXPECT_EQ(TimeSpread::stepOf(nanoseconds(2176)), 17u) << "2048 + 128";
    EXPECT_EQ(TimeSpread::stepOf(nanoseconds(std::int64_t{ 1 } << 40)), TimeSpread::sSteps - 1);

    EXPECT_EQ(TimeSpread::endOf(0), nanoseconds(1088));
    EXPECT_EQ(TimeSpread::endOf(15), nanoseconds(2048));
    EXPECT_EQ(TimeSpread::endOf(16), nanoseconds(2176));
    EXPECT_EQ(TimeSpread::endOf(TimeSpread::sSteps - 1), nanoseconds(std::int64_t{ 1 } << 36));

    // Each time lies under its step's end, and no lower than where the one before ended.
    for (std::int64_t took = 1024; took < (std::int64_t{ 1 } << 36); took += took / 37 + 1) {
        const std::size_t step = TimeSpread::stepOf(nanoseconds(took));
        ASSERT_LT(nanoseconds(took), TimeSpread::endOf(step)) << took;
        if (step > 0) {
            ASSERT_GE(nanoseconds(took), TimeSpread::endOf(step - 1)) << took;
        }
    }
}

/// **A share is the end of the step it lies in, and never over the longest time there was**: of 99 times of 2 µs and
/// one of 1 ms, half and 99 in a hundred are the shorter, and anything more is the longer.
TEST(TimeSpreadTest, aShareIsTheEndOfTheStepItLiesIn) {
    constexpr nanoseconds longest(1000000);
    TimeSpread spread;
    EXPECT_EQ(spread.atShare(0.5, longest), nanoseconds(0)) << "of none";

    const std::size_t two = TimeSpread::stepOf(nanoseconds(2000));
    const std::size_t thousand = TimeSpread::stepOf(longest);
    spread.mCounts[two] = 99;
    spread.mCounts[thousand] = 1;
    EXPECT_EQ(spread.atShare(0.5, longest), nanoseconds(2048)) << "1984 to 2048";
    EXPECT_EQ(spread.atShare(0.99, longest), nanoseconds(2048));
    EXPECT_EQ(TimeSpread::endOf(thousand), nanoseconds(1015808)) << "983040 to 1015808: steps of 32768 from 524288";
    EXPECT_EQ(spread.atShare(0.995, longest), longest);
    EXPECT_EQ(spread.atShare(1.0, longest), longest);
    EXPECT_EQ(spread.atShare(1.0, nanoseconds(1100000)), nanoseconds(1015808)) << "a longest of before this window";
}
} // namespace
} // namespace Common
