#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <memory>
#include <span>
#include <string_view>

#include <gtest/gtest.h>

#include <components/platform/power.hpp>
#include <components/platform/process.hpp>
#include <components/vitals/block.hpp>
#include <components/vitals/board.hpp>
#include <components/vitals/watch/machine.hpp>

namespace Vitals {
namespace {
/// **A figure stands on the board where the system says it, and nowhere else**, so a table of a system that does not
/// say shows no row of noughts.
TEST(VitalsMachineTest, eachFigureStandsWhereTheSystemSaysIt) {
    Board board{ std::span<std::byte>() };
    Machine machine(board);
    const auto now = std::chrono::steady_clock::now();
    machine.read(now);
    board.sample(now);
    machine.read(now + std::chrono::seconds(1));
    board.sample(now + std::chrono::seconds(1));

    const std::unique_ptr<Block> block = std::make_unique<Block>();
    board.copy(*block);
    const auto rows = std::span(block->mFigures).first(block->mFigureCount);
    const auto find = [&](const std::string_view name) { return std::ranges::find(rows, name, &FigureRow::mName); };

    const bool saysStalls = Platform::Process::machineStalls().has_value();
    for (const std::string_view name : { "machine stalled for memory", "machine stalled for disk",
             "machine stalled for CPU", "swapped in", "swapped out" }) {
        ASSERT_EQ(find(name) != rows.end(), saysStalls) << name;
        if (saysStalls) {
            const auto at = static_cast<std::size_t>(find(name) - rows.begin());
            EXPECT_GE(newestOf(block->mSeconds).mValues[at], 0.0f) << name;
        }
    }
    const Platform::Power power = Platform::power();
    ASSERT_EQ(find("on battery") != rows.end(), power.mOnBattery.has_value());
    if (power.mOnBattery.has_value()) {
        EXPECT_FALSE(std::isnan(find("on battery")->mValue));
    }
    EXPECT_EQ(find("held back to save power") != rows.end(), power.mHeldBack.has_value());
}
} // namespace
} // namespace Vitals
