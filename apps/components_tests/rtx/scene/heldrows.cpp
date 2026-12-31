#include <cstdint>

#include <gtest/gtest.h>

#include <components/common/containers/rowindex.hpp>
#include <components/rtx/base/holdtier.hpp>
#include <components/rtx/scene/heldrows.hpp>
#include <components/testing/death.hpp>

namespace Rtx {
namespace {
/// The rows of the table the test stands up, a table of its own.
using Row = RowIndex<struct TestRows>;

/// A table that hands its rows' protected half to the test, as a table's own `add` and drop
/// call it.
struct HeldInts : HeldRows<std::int32_t, Row> {
    using HeldRows::dropRow;
    using HeldRows::freeRow;
    using HeldRows::holdRow;
    using HeldRows::takeRow;
};

/// **A row lives by its holds: the last drop is where it goes, and a freed slot is taken
/// over with none.** What every table counts its holders by, so it is proved once here: a
/// texture held by materials, a rig stood on by meshes, a mesh by its identity and its
/// placements. The freed count moves by one a free and never otherwise, which is what a
/// retire reports what went by.
TEST(RtxHeldRowsTest, aRowIsFreedByTheDropAfterWhichNothingHoldsIt) {
    HeldInts rows;
    const Row first = rows.takeRow(1);
    const Row second = rows.takeRow(2);
    ASSERT_EQ(rows.getLiveCount(), 2u);
    EXPECT_EQ(rows.getHolds(second), 0u) << "a row arrives with no holds";

    // **A row's tier is the best any hold on it states**: kept, then shown over it, then kept again once the
    // shown hold goes, and unheld with none.
    EXPECT_EQ(rows.getTier(second), HoldTier::Unheld);
    rows.holdRow(second, HoldTier::Kept);
    EXPECT_EQ(rows.getTier(second), HoldTier::Kept);
    rows.holdRow(second, HoldTier::Shown);
    EXPECT_EQ(rows.getHolds(second), 2u);
    EXPECT_EQ(rows.getTier(second), HoldTier::Shown);

    // **Counted a tier**: a second hold at the shown tier, and the tier stands until both went.
    rows.holdRow(second, HoldTier::Shown);
    EXPECT_EQ(rows.getHolds(second), 3u);
    EXPECT_FALSE(rows.dropRow(second, HoldTier::Shown));
    EXPECT_EQ(rows.getHolds(second), 2u);
    EXPECT_EQ(rows.getTier(second), HoldTier::Shown);

    // One hold back is still held; the last is where the table frees the row.
    EXPECT_FALSE(rows.dropRow(second, HoldTier::Shown));
    EXPECT_EQ(rows.getTier(second), HoldTier::Kept);
    EXPECT_TRUE(rows.dropRow(second, HoldTier::Kept));
    EXPECT_EQ(rows.getTier(second), HoldTier::Unheld);
    EXPECT_EQ(rows.getFreedCount(), 0u) << "the table frees, not the drop";
    rows.freeRow(second);
    EXPECT_EQ(rows.getFreedCount(), 1u);
    EXPECT_EQ(rows.getLiveCount(), 1u);
    EXPECT_FALSE(rows.isLive(second));
    EXPECT_TRUE(rows.isLive(first));

    // A freed slot is taken over with no holds, whatever its last tenant carried.
    const Row again = rows.takeRow(4);
    EXPECT_EQ(again, second) << "the lowest free slot";
    EXPECT_EQ(rows.getHolds(again), 0u);

    rows.holdRow(first, HoldTier::Shown);
    TestingOpenMW::expectAssertDies(
        [&] { rows.dropRow(first, HoldTier::Kept); }, "a slot given back at a tier more often than it was held at it"
    );
    TestingOpenMW::expectAssertDies([&] { rows.holdRow(first, HoldTier::Unheld); }, "a hold that states no tier");
    TestingOpenMW::expectAssertDies([&] { rows.freeRow(first); }, "a slot freed while something holds it");
}
} // namespace
} // namespace Rtx
