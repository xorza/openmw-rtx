#include <cstddef>
#include <optional>
#include <span>

#include <gtest/gtest.h>

#include <apps/openmw/mwrender/rtx/frame/videomemoryvitals.hpp>
#include <components/rtx/renderer/memoryreport.hpp>
#include <components/testing/figureof.hpp>
#include <components/vitals/board.hpp>

namespace MWRender {
namespace {
using TestingOpenMW::figureOf;

/// The video heap is the one the report names, and a driver that states no budget leaves the heap's figures unset.
TEST(MWRenderVideoMemoryVitalsTest, theVideoHeapIsToldAgainstItsBudget) {
    Vitals::Board board{ std::span<std::byte>() };
    const VideoMemoryVitals vitals(board);

    Rtx::MemoryReport memory{ .mHeapCount = 2, .mVideoHeap = 1, .mUses = { .mContent = 300 } };
    vitals.tell(memory);
    EXPECT_EQ(figureOf(board, "video memory"), std::nullopt);
    EXPECT_EQ(figureOf(board, "video memory of the content"), 300.0);

    memory.mHeaps[0] = { .mBudget = 1, .mHeld = 9 };
    memory.mHeaps[1] = { .mBudget = 1000, .mHeld = 1000 };
    vitals.tell(memory);
    EXPECT_EQ(figureOf(board, "video memory"), 1000.0);
    EXPECT_EQ(figureOf(board, "video memory budget"), 1000.0);
    EXPECT_EQ(figureOf(board, "video memory over budget"), 0.0) << "all of the budget is not past it";

    memory.mHeaps[1].mHeld = 1001;
    vitals.tell(memory);
    EXPECT_EQ(figureOf(board, "video memory over budget"), 1.0);
}
} // namespace
} // namespace MWRender
