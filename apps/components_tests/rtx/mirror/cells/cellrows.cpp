#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

#include <gtest/gtest.h>

#include <osg/Vec2i>

#include <apps/components_tests/rtx/support/allocations.hpp>
#include <components/rtx/mirror/cells/cellrows.hpp>

namespace Rtx
{
    namespace
    {
        /// A row of one list, which counts how often it was emptied.
        struct Row
        {
            osg::Vec2i mCell;
            std::vector<std::int32_t> mList;
            std::size_t mReused = 0;

            void reuse()
            {
                mList.clear();
                ++mReused;
            }
        };

        Row& holdAt(CellRows<Row>& rows, const osg::Vec2i& cell)
        {
            Row& row = rows.spare();
            row.mCell = cell;
            rows.hold(row);
            return row;
        }

        std::vector<std::pair<std::int32_t, std::int32_t>> cellsOf(const CellRows<Row>& rows)
        {
            std::vector<std::pair<std::int32_t, std::int32_t>> cells;
            for (const Row& row : rows)
                cells.emplace_back(row.mCell.x(), row.mCell.y());
            return cells;
        }

        /// **A row never moves, is found by its cell, and is walked in the cells' order whatever order it was held
        /// in**: four cells held out of order are walked by `x` and then `y`, each found where it was put and none
        /// where no cell is held. Those a keep refuses are let go of in that order, each emptied once and after its
        /// letting go, which meets the rows kept already closed up; and the next cell held takes a row let go of, with
        /// the room its list grew, where a row a cell had moved every row behind it. A row filled and not yet held is
        /// met by no walk.
        TEST(RtxCellRowsTest, aRowNeverMovesAndIsWalkedInTheCellsOrder)
        {
            CellRows<Row> rows;
            Row& far = holdAt(rows, osg::Vec2i(2, 0));
            Row& near = holdAt(rows, osg::Vec2i(0, 1));
            Row& first = holdAt(rows, osg::Vec2i(0, 0));
            Row& middle = holdAt(rows, osg::Vec2i(1, 5));
            far.mList.assign(100, 7);
            EXPECT_EQ(rows.size(), 4u);
            EXPECT_EQ(cellsOf(rows),
                (std::vector<std::pair<std::int32_t, std::int32_t>>{ { 0, 0 }, { 0, 1 }, { 1, 5 }, { 2, 0 } }));
            EXPECT_EQ(rows.find(osg::Vec2i(0, 1)), &near);
            EXPECT_EQ(rows.find(osg::Vec2i(2, 0)), &far);
            EXPECT_EQ(rows.find(osg::Vec2i(1, 0)), nullptr);
            EXPECT_TRUE(rows.contains(osg::Vec2i(1, 5)));
            EXPECT_FALSE(rows.contains(osg::Vec2i(5, 1)));

            std::vector<std::pair<std::int32_t, std::int32_t>> gone;
            const std::size_t count = rows.letGoUnless([](const Row& row) { return row.mCell.y() != 0; },
                [&](Row& row) {
                    gone.emplace_back(row.mCell.x(), row.mCell.y());
                    EXPECT_EQ(row.mReused, 0u) << "emptied before it was let go of";
                    EXPECT_EQ(rows.size(), 2u) << "the kept closed up before any is let go of";
                    EXPECT_FALSE(rows.contains(row.mCell));
                });
            EXPECT_EQ(count, 2u);
            EXPECT_EQ(gone, (std::vector<std::pair<std::int32_t, std::int32_t>>{ { 0, 0 }, { 2, 0 } }));
            EXPECT_EQ(first.mReused, 1u);
            EXPECT_EQ(far.mReused, 1u);
            EXPECT_EQ(near.mReused, 0u);
            EXPECT_EQ(cellsOf(rows), (std::vector<std::pair<std::int32_t, std::int32_t>>{ { 0, 1 }, { 1, 5 } }));
            EXPECT_EQ(rows.find(osg::Vec2i(0, 1)), &near) << "a row kept stands where it stood";
            EXPECT_EQ(rows.find(osg::Vec2i(1, 5)), &middle);

            // The last let go of is the first taken again, with its room; unfiled, it is in no walk.
            Row& again = rows.spare();
            EXPECT_EQ(&again, &far);
            EXPECT_GE(again.mList.capacity(), 100u);
            EXPECT_TRUE(again.mList.empty());
            EXPECT_EQ(rows.size(), 2u);
            again.mCell = osg::Vec2i(-3, 9);
            rows.hold(again);
            EXPECT_EQ(
                cellsOf(rows), (std::vector<std::pair<std::int32_t, std::int32_t>>{ { -3, 9 }, { 0, 1 }, { 1, 5 } }));

            // **A cell let go of and one held allocate nothing once the rows are made.**
            EXPECT_EQ(Testing::allocationsIn([&] {
                rows.letGoUnless([](const Row& row) { return row.mCell.x() != 1; }, [](Row&) {});
                holdAt(rows, osg::Vec2i(4, 4));
                holdAt(rows, osg::Vec2i(-9, 0));
            }),
                0u);
            EXPECT_EQ(rows.size(), 4u);
        }
    }
}
