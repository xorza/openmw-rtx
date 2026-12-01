#include <cstdint>
#include <vector>

#include <gtest/gtest.h>

#include <apps/components_tests/rtx/support/death.hpp>
#include <components/rtx/common/holdtier.hpp>
#include <components/rtx/common/index.hpp>
#include <components/rtx/scene/residentrows.hpp>
#include <components/rtx/scene/restqueue.hpp>

namespace Rtx
{
    namespace
    {
        using Row = RowIndex<struct TestResidents>;

        struct Resident
        {
            std::int32_t mValue = 0;
            bool mStands = false;
            RestPlace<Row> mRest{};
        };

        /// A table that hands its rows' protected half to the test, as a table's own take, drop and release call
        /// it.
        struct Residents : ResidentRows<Resident, Row>
        {
            using ResidentRows::dropRow;
            using ResidentRows::freeRow;
            using ResidentRows::holdRow;
            using ResidentRows::restRow;
            using ResidentRows::takeRow;
            using ResidentRows::wakeRow;

            Row take(const std::int32_t value) { return takeRow(Resident{ .mValue = value }); }
        };

        /// The rows that rest, oldest first, as the queue links them.
        std::vector<std::uint32_t> resting(Residents& rows)
        {
            rows.settleResting();
            std::vector<std::uint32_t> order;
            for (Row row = rows.getResting().first(); row != sNoRow; row = rows.getRows()[row].mRest.mAfter)
                order.push_back(row.at());
            return order;
        }

        /// **What rests is filed a batch at a time, each batch by its slots, and a wake takes a row out wherever it
        /// is.** Rows 2 and 0 rest before a settling and file as 0, 2; row 1 rests after it and files behind them.
        /// The oldest a rule lets go is the first the rule answers, here the first of an even value. The device's
        /// word is the row's flag, and a scene built anew takes every one down. A slot's tenant counts its frees.
        TEST(RtxResidentRowsTest, rowsRestInBatchesBySlotAndWakeFromAnywhere)
        {
            Residents rows;
            const Row first = rows.take(10);
            const Row second = rows.take(11);
            const Row third = rows.take(12);
            EXPECT_EQ(rows.getResting().getCount(), 0u);
            EXPECT_EQ(rows.oldestResting([](const Resident&) { return true; }), sNoRow);

            rows.setStanding(first, true);
            rows.setStanding(third, true);
            EXPECT_TRUE(rows.getRows()[first].mStands);
            EXPECT_FALSE(rows.getRows()[second].mStands);

            rows.restRow(third);
            rows.restRow(first);
            EXPECT_EQ(rows.getResting().getCount(), 2u);
            EXPECT_EQ(rows.getResting().first(), sNoRow) << "a batch filed before it was settled";
            EXPECT_EQ(resting(rows), (std::vector<std::uint32_t>{ 0, 2 }));
            rows.restRow(second);
            EXPECT_EQ(resting(rows), (std::vector<std::uint32_t>{ 0, 2, 1 }));

            EXPECT_EQ(rows.oldestResting([](const Resident&) { return true; }), first);
            EXPECT_EQ(rows.oldestResting([](const Resident& row) { return row.mValue % 2 != 0; }), second);
            EXPECT_EQ(rows.oldestResting([](const Resident& row) { return row.mValue > 12; }), sNoRow);

            // Out of the middle of the list, and out of a batch not yet filed.
            rows.wakeRow(third);
            EXPECT_EQ(resting(rows), (std::vector<std::uint32_t>{ 0, 1 }));
            rows.restRow(third);
            rows.wakeRow(third);
            EXPECT_EQ(rows.getResting().getCount(), 2u);
            EXPECT_EQ(resting(rows), (std::vector<std::uint32_t>{ 0, 1 }));
            EXPECT_FALSE(rows.getRows()[third].mRest.mResting);

            rows.standNothing();
            EXPECT_FALSE(rows.getRows()[first].mStands);
            EXPECT_FALSE(rows.getRows()[third].mStands);

            // A tenant a free, and never while the row rests.
            EXPECT_EQ(rows.generationOf(third), 0u);
            Testing::expectAssertDies([&] { rows.freeRow(first); }, "a slot freed while it rests");
            rows.freeRow(third);
            EXPECT_EQ(rows.generationOf(third), 1u) << "a slot freed is another tenant's next";
            EXPECT_EQ(rows.generationOf(first), 0u);
            const Row again = rows.take(13);
            EXPECT_EQ(again, third);
            EXPECT_EQ(rows.generationOf(again), 1u);
            rows.holdRow(again, HoldTier::Kept);
            EXPECT_EQ(rows.getTier(again), HoldTier::Kept);
            EXPECT_TRUE(rows.dropRow(again, HoldTier::Kept));

            rows.freeRow(again);
            Testing::expectAssertDies(
                [&] { rows.setStanding(again, true); }, "a row said to stand that the table holds no more");
        }
    }
}
