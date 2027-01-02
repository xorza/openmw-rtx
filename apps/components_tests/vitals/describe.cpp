#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <tuple>
#include <vector>

#include <gtest/gtest.h>

#include <components/vitals/block.hpp>
#include <components/vitals/board.hpp>
#include <components/vitals/describe.hpp>
#include <components/vitals/figure.hpp>
#include <components/vitals/flag.hpp>
#include <components/vitals/limit.hpp>

namespace Vitals {
namespace {
using std::chrono::seconds;

constexpr double sMebibyte = 1024.0 * 1024.0;
constexpr double sGibibyte = 1024.0 * sMebibyte;

constexpr Flag sMemoryLow{ .mName = "memory-low", .mWeight = Weight::Sign };
constexpr Flag sThrash{ .mName = "cache-thrash", .mWeight = Weight::Sign };
constexpr Flag sBroken{ .mName = "broken", .mWeight = Weight::Fault };

TEST(VitalsDescribeTest, aValueKeepsThreeDigitsAndItsUnit) {
    EXPECT_EQ(describeValue(310.4 * sMebibyte, Unit::Bytes, Kind::Level), "310 MiB");
    EXPECT_EQ(describeValue(2.14 * sGibibyte, Unit::Bytes, Kind::Level), "2.14 GiB");
    EXPECT_EQ(describeValue(512.0, Unit::Bytes, Kind::Level), "0.5 KiB");
    EXPECT_EQ(describeValue(90.0 * sMebibyte, Unit::Bytes, Kind::Total), "90 MiB/s");
    EXPECT_EQ(describeValue(0.64, Unit::Share, Kind::Level), "64%");
    EXPECT_EQ(describeValue(0.64, Unit::Share, Kind::Total), "64%") << "seconds a second";
    EXPECT_EQ(describeValue(0.0004, Unit::Share, Kind::Level), "0.04%");
    EXPECT_EQ(describeValue(16.66, Unit::Milliseconds, Kind::Level), "16.7 ms");
    EXPECT_EQ(describeValue(12345.0, Unit::Number, Kind::Level), "12345");
    EXPECT_EQ(describeValue(0.0, Unit::Number, Kind::Level), "0");
    EXPECT_EQ(describeValue(-3.0 * sGibibyte, Unit::Bytes, Kind::Level), "-3 GiB");
}

/// The figure a limit judges comes first though it moved least, memory that hardly moved and a time that did are left
/// out, and the flags stand by weight, each with its latest incident.
TEST(VitalsDescribeTest, theLastMinuteIsToldInTwoLines) {
    Board board{ std::span<std::byte>() };
    const Figure memory = board.addFigure("memory available", Unit::Bytes, Kind::Level);
    const Figure game = board.addFigure("this game", Unit::Bytes, Kind::Level);
    const Figure still = board.addFigure("still", Unit::Bytes, Kind::Level);
    const Figure frame = board.addFigure("frame", Unit::Milliseconds, Kind::Level);
    std::ignore = board.addFigure("unset", Unit::Number, Kind::Level);
    board.addLimit(
        { .mFigure = memory,
            .mSide = Limit::Side::Under,
            .mBound = sGibibyte,
            .mFor = seconds(5),
            .mFlag = &sMemoryLow }
    );

    // Raised at the clock's own now, so the samples reach back from it.
    const auto end = std::chrono::steady_clock::now() + seconds(1);
    const auto sample = [&](const std::int32_t before, const double available, const double held) {
        memory.set(available);
        game.set(held);
        still.set(100.0 - before / 60.0);
        frame.set(1.0 + before);
        board.sample(end - seconds(before));
    };
    sample(61, 9.0 * sGibibyte, sGibibyte);
    for (std::int32_t before = 60; before > 0; --before) {
        sample(before, before > 46 ? 2.1 * sGibibyte : 0.9 * sGibibyte, 4.0 * sGibibyte);
    }
    sample(0, 90.0 * sMebibyte, 8.0 * sGibibyte);
    board.raise(sThrash, { .mSubject = "images" });
    board.raise(sThrash, { .mSubject = "models", .mNote = "90 a second", .mWorst = 90.0 });
    board.raise(sBroken, { .mSubject = "mesh.nif" });

    const auto copy = std::make_unique<Block>();
    board.copy(*copy);
    std::vector<std::string> lines;
    describe(*copy, lines);
    ASSERT_EQ(lines.size(), 2u);
    EXPECT_EQ(lines[0], "In the last minute: memory available 2.1 GiB to 90 MiB, this game 4 GiB to 8 GiB");
    EXPECT_EQ(
        lines[1],
        "Flagged: broken \"mesh.nif\" 1 s before the end; "
        "memory-low \"memory available\" (90 MiB) 0 s before the end; "
        "cache-thrash, 2 times, last \"models\" (90 a second) 1 s before the end"
    );
}

TEST(VitalsDescribeTest, aFlagThatNamesNothingIsToldWithoutAName) {
    Board board{ std::span<std::byte>() };
    board.raise(sBroken, {});
    const auto flagged = [&] {
        board.sample(std::chrono::steady_clock::now());
        const auto copy = std::make_unique<Block>();
        board.copy(*copy);
        std::vector<std::string> lines;
        describe(*copy, lines);
        return lines.empty() ? std::string() : lines.back();
    };
    EXPECT_EQ(flagged(), "Flagged: broken 0 s before the end");
    board.raise(sBroken, {});
    EXPECT_EQ(flagged(), "Flagged: broken, 2 times 0 s before the end");
    board.raise(sBroken, { .mSubject = "", .mNote = "3 pages", .mWorst = 3.0 });
    EXPECT_EQ(flagged(), "Flagged: broken, 3 times, last (3 pages) 0 s before the end");
}

TEST(VitalsDescribeTest, anEmptyBlockSaysNothing) {
    const auto block = std::make_unique<Block>();
    std::vector<std::string> lines{ "left" };
    describe(*block, lines);
    EXPECT_TRUE(lines.empty());
    std::string table = "left";
    describeHistory(*block, table);
    EXPECT_EQ(table, "seconds before the end\n");
}

/// A figure added behind the first row leaves its place in that row empty, and the minutes end where the seconds begin.
TEST(VitalsDescribeTest, theHistoryIsATable) {
    Board board{ std::span<std::byte>() };
    const auto start = std::chrono::steady_clock::now();
    const Figure first = board.addFigure("first", Unit::Milliseconds, Kind::Level);
    first.set(1.5);
    board.sample(start);
    const Figure later = board.addFigure("later", Unit::Bytes, Kind::Total);
    later.set(2.0 * 94371840.0);
    board.sample(start + seconds(2));

    const auto copy = std::make_unique<Block>();
    board.copy(*copy);

    // The board's own two stand before them, and how long a sample took is not the test's to say.
    std::string table;
    describeHistory(*copy, table);
    EXPECT_TRUE(table.starts_with(
        "seconds before the end\tvitals without room\tvitals sample, ms\tfirst, ms\tlater, bytes a second\n"
        "2.0\t0\t\t1.5\t\n"
        "0.0\t0\t"
    )) << table;
    EXPECT_TRUE(table.ends_with("\t1.5\t94371840\n")) << table;

    for (std::int32_t at = 3; at < 182; ++at) {
        board.sample(start + seconds(at));
    }
    board.copy(*copy);
    ASSERT_EQ(copy->mMinutes.mKept, 3u);
    describeHistory(*copy, table);
    EXPECT_EQ(std::ranges::count(table, '\n'), 1 + 1 + 120) << "a heading, the one minute before the seconds, and they";
}
} // namespace
} // namespace Vitals
