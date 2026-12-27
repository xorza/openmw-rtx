#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <optional>
#include <span>
#include <vector>

#include <gtest/gtest.h>

#include <vulkan/vulkan_core.h>

#include <apps/components_tests/rtxvulkan/support/device/harness.hpp>
#include <apps/components_tests/rtxvulkan/support/device/heldsubmit.hpp>
#include <apps/components_tests/rtxvulkan/support/device/hostwritten.hpp>
#include <components/rtx/common/index.hpp>
#include <components/rtxvulkan/device/lifetime/graveyard.hpp>
#include <components/rtxvulkan/device/lifetime/timeline.hpp>
#include <components/rtxvulkan/device/queue/batch.hpp>
#include <components/rtxvulkan/device/queue/blockedbuffer.hpp>
#include <components/rtxvulkan/device/queue/blockrun.hpp>
#include <components/rtxvulkan/device/queue/commands.hpp>
#include <components/rtxvulkan/device/queue/frameslots.hpp>
#include <components/rtxvulkan/device/queue/slottable.hpp>
#include <components/rtxvulkan/device/queue/uploads.hpp>

namespace Rtx
{
    namespace
    {
        struct TestRow
        {
            std::uint32_t mValue = 0;
        };

        /// What a copy would be written from, and what it would be written with.
        ///
        /// **Most of these tests ask the bookkeeping and not the picture**: the debt, which rows a copy is about to be
        /// given, is where every failure this type replaced lived. What a copy holds is read back on the queue where a
        /// test asks it (`readCopy`).
        /// The rows of the table these tests stand up, a table of their own.
        using Row = RowIndex<struct TestRows>;

        /// A debt as the rows' positions, in the order it was named, which is what a gtest comparison takes.
        std::vector<std::uint32_t> listed(std::span<const Row> owed)
        {
            std::vector<std::uint32_t> at;
            for (const Row row : owed)
                at.push_back(row.at());
            return at;
        }

        class RtxSlotTableTest : public Testing::DeviceTest
        {
        protected:
            void SetUp() override
            {
                Testing::DeviceTest::SetUp();
                mTable.emplace(getDevice().getMakers(), 2, VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT, "test");
            }

            /// Which rows `slot` is owed, sorted so that a debt compares equal whatever order it arrived in. **Not
            /// deduplicated**, because whether a row is named twice is one of the things these tests ask about.
            std::vector<std::uint32_t> owedBy(std::uint32_t slot)
            {
                std::vector<std::uint32_t> sorted = listed(mTable->getOwed(FrameSlot{ slot }));
                std::sort(sorted.begin(), sorted.end());
                return sorted;
            }

            void sync(std::uint32_t slot) { syncTable(*mTable, slot); }

            /// Pays `slot`'s debt of `table` through a batch flushed here.
            void syncTable(SlotTable<TestRow, Row>& table, std::uint32_t slot)
            {
                Testing::flushWriting(getPool(), [&](Uploads& uploads) { table.sync(FrameSlot{ slot }, uploads); });
            }

            /// What `slot`'s copy of `table` holds of its first `rows` rows, copied out on the queue.
            std::vector<std::uint32_t> readCopy(
                const SlotTable<TestRow, Row>& table, std::uint32_t slot, std::size_t rows)
            {
                const VkDeviceSize bytes = rows * sizeof(TestRow);
                const Buffer read
                    = Buffer::readBack(getDevice().getMakers(), bytes, VK_BUFFER_USAGE_TRANSFER_DST_BIT, "test");
                getPool().submitAndWait([&](VkCommandBuffer commands) {
                    table.getCopy(FrameSlot{ slot }).copyTo(commands, read, bytes);
                    read.orderForHostRead(commands);
                });

                std::vector<std::uint32_t> held(rows);
                std::memcpy(held.data(), read.map(), bytes);
                return held;
            }

            /// Made once the device stands.
            std::optional<SlotTable<TestRow, Row>> mTable;
        };

        /// A row written is owed by every copy, and paying one copy leaves the other owing it.
        ///
        /// This is the failure that put terrain a frame behind: one table subscribed to a narrower
        /// set of the scene's change lists than the other, so its second copy was never told.
        TEST_F(RtxSlotTableTest, aRowWrittenIsOwedByEveryCopyUntilThatCopyIsSynced)
        {
            mTable->grow(4);
            sync(0);
            sync(1);
            ASSERT_FALSE(mTable->owes(FrameSlot{ 0 }));
            ASSERT_FALSE(mTable->owes(FrameSlot{ 1 }));

            mTable->write(Row(2)).mValue = 7;

            EXPECT_EQ(owedBy(0), (std::vector<std::uint32_t>{ 2 }));
            EXPECT_EQ(owedBy(1), (std::vector<std::uint32_t>{ 2 }));

            sync(0);
            EXPECT_FALSE(mTable->owes(FrameSlot{ 0 })) << "the copy that was paid still owes";
            EXPECT_EQ(owedBy(1), (std::vector<std::uint32_t>{ 2 })) << "the copy that was not paid forgot";

            sync(1);
            EXPECT_FALSE(mTable->owes(FrameSlot{ 1 }));

            // A row rewritten as it stands owes nothing and counts no write, and one rewritten
            // otherwise is a write like any other.
            const std::uint64_t writes = mTable->getWrites();
            mTable->writeChanged(Row(2), TestRow{ .mValue = 7 });
            EXPECT_FALSE(mTable->owes(FrameSlot{ 0 })) << "a row rewritten as it stood was owed";
            EXPECT_EQ(mTable->getWrites(), writes) << "a row rewritten as it stood counted a write";

            mTable->writeChanged(Row(2), TestRow{ .mValue = 8 });
            EXPECT_EQ(mTable->getRows()[Row(2)].mValue, 8u);
            EXPECT_EQ(owedBy(0), (std::vector<std::uint32_t>{ 2 }));
            EXPECT_EQ(owedBy(1), (std::vector<std::uint32_t>{ 2 }));
            EXPECT_EQ(mTable->getWrites(), writes + 1);
        }

        /// A copy owes every row written since it was last paid, however many frames that spans.
        ///
        /// The second copy is written every other frame, so what it owes is two frames of changes
        /// and not one. A debt taken from the current frame's list alone loses the older half.
        TEST_F(RtxSlotTableTest, aCopyOwesEveryRowWrittenSinceItWasLastPaid)
        {
            mTable->grow(8);
            sync(0);
            sync(1);

            mTable->write(Row(1));
            sync(0);
            mTable->write(Row(3));
            sync(0);
            mTable->write(Row(5));

            EXPECT_EQ(owedBy(0), (std::vector<std::uint32_t>{ 5 })) << "the copy paid twice owes only the last";
            EXPECT_EQ(owedBy(1), (std::vector<std::uint32_t>{ 1, 3, 5 })) << "three frames of changes, one copy";

            sync(1);
            EXPECT_FALSE(mTable->owes(FrameSlot{ 1 }));
        }

        /// **A copy holds the rows the host wrote once it is synced, whichever way the build's writes
        /// travel**: the whole table the first time, then the rows written since, adjacent ones as
        /// one run, and every row it held before kept where it stands. The second copy, never synced
        /// until the end, owes the whole table and is written whole.
        TEST_F(RtxSlotTableTest, aSyncedCopyHoldsTheRowsTheHostWrote)
        {
            SlotTable<TestRow, Row> table(getDevice().getMakers(), 2, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, "test");
            table.grow(8);
            for (const Row at : everyRow<Row>(8))
                table.write(at).mValue = 100 + at.at();
            syncTable(table, 0);
            EXPECT_EQ(readCopy(table, 0, 8), (std::vector<std::uint32_t>{ 100, 101, 102, 103, 104, 105, 106, 107 }));

            table.write(Row(2)).mValue = 2;
            table.write(Row(6)).mValue = 6;
            table.write(Row(3)).mValue = 3;
            syncTable(table, 0);
            const std::vector<std::uint32_t> expected{ 100, 101, 2, 3, 104, 105, 6, 107 };
            EXPECT_EQ(readCopy(table, 0, 8), expected) << "rows 2 and 3 one run, row 6 another, the rest kept";

            syncTable(table, 1);
            EXPECT_EQ(readCopy(table, 1, 8), expected) << "the copy synced last, whole";
        }

        /// Growing owes the appended rows and nothing else: a row keeps its offset.
        TEST_F(RtxSlotTableTest, growingOwesWhatWasAppendedAndNotWhatWasAlreadyThere)
        {
            mTable->grow(3);
            sync(0);
            sync(1);

            const std::uint64_t writes = mTable->getWrites();
            mTable->grow(6);

            EXPECT_EQ(owedBy(0), (std::vector<std::uint32_t>{ 3, 4, 5 }));
            EXPECT_EQ(owedBy(1), (std::vector<std::uint32_t>{ 3, 4, 5 }));
            EXPECT_FALSE(mTable->owesEverything(FrameSlot{ 0 })) << "a growth rewrote rows that had not moved";
            EXPECT_EQ(mTable->getWrites(), writes + 1) << "a growth went uncounted";

            mTable->grow(6);
            EXPECT_EQ(mTable->getWrites(), writes + 1) << "a growth by nothing counted a write";
        }

        /// A copy that has never been written owes the whole table, and paying it clears that.
        TEST_F(RtxSlotTableTest, aCopyNothingHasWrittenOwesTheWholeTable)
        {
            EXPECT_TRUE(mTable->owesEverything(FrameSlot{ 0 }));
            EXPECT_TRUE(mTable->owesEverything(FrameSlot{ 1 }));

            mTable->grow(5);
            mTable->write(Row(0)).mValue = 1;

            EXPECT_TRUE(mTable->owesEverything(FrameSlot{ 0 })) << "a row named where the whole table is owed";

            sync(0);
            EXPECT_FALSE(mTable->owes(FrameSlot{ 0 }));
            EXPECT_TRUE(mTable->owesEverything(FrameSlot{ 1 })) << "paying one copy answered for the other";
        }

        /// The rows are the one answer every copy is written from, so a write is visible in them at
        /// once and a copy paid later reads the value as it then stands rather than as it was.
        TEST_F(RtxSlotTableTest, theRowsAreTheOneAnswerEveryCopyIsWrittenFrom)
        {
            mTable->grow(2);
            sync(0);
            sync(1);

            mTable->write(Row(1)).mValue = 10;
            sync(0);
            mTable->write(Row(1)).mValue = 20;

            EXPECT_EQ(mTable->getRows()[Row(1)].mValue, 20u);
            EXPECT_EQ(owedBy(1), (std::vector<std::uint32_t>{ 1 })) << "one row named twice is one row to write";

            sync(1);
            EXPECT_EQ(mTable->getRows()[Row(1)].mValue, 20u) << "syncing changed the answer";
        }

        /// A copy's buffer grows with the table and never with the frame count.
        ///
        /// **Doubling has to be asked for and not taken.** A growth strategy applied whether or not the buffer is too
        /// small remakes it on every sync, twice as large each time, and ends at `VK_ERROR_OUT_OF_DEVICE_MEMORY`.
        TEST_F(RtxSlotTableTest, syncingWithoutGrowingLeavesTheBufferWhereItIs)
        {
            mTable->grow(64);
            sync(0);

            const VkDeviceSize settled = mTable->getCopyBytes(FrameSlot{ 0 });
            ASSERT_GE(settled, 64 * sizeof(TestRow));

            for (std::int32_t frame = 0; frame < 8; ++frame)
            {
                mTable->write(Row(1)).mValue = static_cast<std::uint32_t>(frame);
                sync(0);
            }

            EXPECT_EQ(mTable->getCopyBytes(FrameSlot{ 0 }), settled)
                << "the buffer was made again by a sync that fitted";
        }

        /// A table that keeps growing is made again a logarithmic number of times, not once a row.
        TEST_F(RtxSlotTableTest, aTableThatKeepsGrowingDoublesRatherThanFollowingEachRow)
        {
            mTable->grow(1);
            sync(0);

            VkDeviceSize remade = 0;
            VkDeviceSize was = mTable->getCopyBytes(FrameSlot{ 0 });
            for (std::size_t rows = 2; rows <= 512; ++rows)
            {
                mTable->grow(rows);
                sync(0);
                if (mTable->getCopyBytes(FrameSlot{ 0 }) != was)
                {
                    ++remade;
                    was = mTable->getCopyBytes(FrameSlot{ 0 });
                }
            }

            // 512 rows reached by doubling from one is nine growths, and the count must not depend
            // on how many rows were added between them.
            EXPECT_LE(remade, 10u) << "the buffer followed the row count instead of doubling";
            EXPECT_GE(mTable->getCopyBytes(FrameSlot{ 0 }), 512 * sizeof(TestRow));

            // **And a table reserved is made once at its room**, every copy of it, and grows past
            // it by doubling from there: 1024 rows of four bytes, then 2048.
            SlotTable<TestRow, Row> reserved(
                getDevice().getMakers(), 2, VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT, "reserved");
            reserved.reserve(1024);
            for (std::uint32_t slot = 0; slot < 2; ++slot)
            {
                EXPECT_EQ(reserved.getCopyBytes(FrameSlot{ slot }), 1024 * sizeof(TestRow));
                EXPECT_TRUE(reserved.owesEverything(FrameSlot{ slot }));
            }
            for (std::size_t rows = 1; rows <= 1024; rows *= 2)
            {
                reserved.grow(rows);
                syncTable(reserved, 0);
                EXPECT_EQ(reserved.getCopyBytes(FrameSlot{ 0 }), 1024 * sizeof(TestRow)) << "at " << rows << " rows";
            }
            reserved.grow(1025);
            syncTable(reserved, 0);
            EXPECT_EQ(reserved.getCopyBytes(FrameSlot{ 0 }), 2048 * sizeof(TestRow));
        }

        /// Blocks keep the same account as rows: named by `write`, cleared only by `sync`. **And a copy whose owner
        /// joins its blocks makes no table of its own**: grown from two blocks to three, each copy with a table
        /// buries the one it had made, and each copy of blocks alone buries nothing, where it made and buried a table
        /// of addresses nothing read.
        TEST_F(RtxSlotTableTest, blocksOweEveryRunNamedSinceThatCopyWasLastFilled)
        {
            SlotBlocks<Row> blocks(getDevice().getMakers(), 2, 64, sizeof(std::uint32_t),
                VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT, "test blocks");
            Batch setup(getPool());
            blocks.reserve(setup, 128);
            setup.flush();
            {
                // Each of the two copies buries the table it made of two blocks as it makes one of three, and a table
                // is one buffer, whose handle is one burial. Read before the flush, whose wait ends what was buried.
                const std::size_t buried = getDevice().getGraveyard().getHeldCount();
                Batch growing(getPool());
                blocks.reserve(growing, 129);
                EXPECT_EQ(blocks.at(FrameSlot{ 0 }).getRun().getAddresses().size(), 3u);
                EXPECT_EQ(getDevice().getGraveyard().getHeldCount() - buried, 2u);
                growing.flush();

                SlotBlocks<Row, BlockRun> joined(getDevice().getMakers(), 2, 64, sizeof(std::uint32_t),
                    VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT, "joined blocks");
                Batch first(getPool());
                joined.reserve(first, 128);
                first.flush();
                const std::size_t before = getDevice().getGraveyard().getHeldCount();
                Batch second(getPool());
                joined.reserve(second, 129);
                EXPECT_EQ(joined.at(FrameSlot{ 0 }).getAddresses().size(), 3u);
                EXPECT_EQ(getDevice().getGraveyard().getHeldCount(), before) << "a table made that nothing reads";
                second.flush();
            }

            blocks.write(Row(2));
            blocks.write(Row(5));

            std::vector<std::uint32_t> filled;
            blocks.sync(FrameSlot{ 0 }, [&](const Row at, BlockedBuffer&) { filled.push_back(at.at()); });
            EXPECT_EQ(filled, (std::vector<std::uint32_t>{ 2, 5 }));
            EXPECT_TRUE(blocks.getOwed(FrameSlot{ 0 }).empty()) << "the copy that was filled still owes";

            blocks.write(Row(9));

            filled.clear();
            blocks.sync(FrameSlot{ 1 }, [&](const Row at, BlockedBuffer&) { filled.push_back(at.at()); });
            EXPECT_EQ(filled, (std::vector<std::uint32_t>{ 2, 5, 9 }))
                << "the copy that was not filled forgot two runs";
        }

        /// A run named twice before its copy is filled is one run to copy, not two.
        ///
        /// A value settled in two steps names its run on both, and a block table's run is a mesh's
        /// vertices — so the second copy is the whole mesh again for a picture that cannot differ.
        TEST_F(RtxSlotTableTest, blocksCopyARunNamedTwiceOnce)
        {
            SlotBlocks<Row> blocks(getDevice().getMakers(), 2, 64, sizeof(std::uint32_t),
                VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT, "test blocks");
            Batch setup(getPool());
            blocks.reserve(setup, 128);
            setup.flush();

            blocks.write(Row(4));
            blocks.write(Row(4));

            const std::array<Row, 2> again{ Row(4), Row(7) };
            blocks.write(again);

            EXPECT_EQ(listed(blocks.getOwed(FrameSlot{ 0 })), (std::vector<std::uint32_t>{ 4, 7 }))
                << "a run was owed twice";

            std::vector<std::uint32_t> filled;
            blocks.sync(FrameSlot{ 0 }, [&](const Row at, BlockedBuffer&) { filled.push_back(at.at()); });
            EXPECT_EQ(filled, (std::vector<std::uint32_t>{ 4, 7 }))
                << "a run named three times was copied more than once";

            // The order is the order the runs were first named, so a debt reads as the work arrived
            // rather than as whatever a set happened to hold.
            blocks.write(Row(9));
            blocks.write(Row(1));
            EXPECT_EQ(listed(blocks.getOwed(FrameSlot{ 0 })), (std::vector<std::uint32_t>{ 9, 1 }));
        }

        /// `settle` says a copy holds everything there is, which is how a load ends.
        TEST_F(RtxSlotTableTest, settlingSaysACopyHoldsEverythingThereIs)
        {
            SlotBlocks<Row> blocks(getDevice().getMakers(), 2, 64, sizeof(std::uint32_t),
                VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT, "test blocks");
            Batch setup(getPool());
            blocks.reserve(setup, 128);
            setup.flush();

            blocks.write(Row(3));
            blocks.settle(FrameSlot{ 0 });

            std::vector<std::uint32_t> filled;
            blocks.sync(FrameSlot{ 0 }, [&](const Row at, BlockedBuffer&) { filled.push_back(at.at()); });
            EXPECT_TRUE(filled.empty()) << "a settled copy was filled again";

            blocks.sync(FrameSlot{ 1 }, [&](const Row at, BlockedBuffer&) { filled.push_back(at.at()); });
            EXPECT_EQ(filled, (std::vector<std::uint32_t>{ 3 })) << "settling one copy answered for the other";
        }

        /// A table with nothing in it still has a buffer, because the frame carries an address for it.
        TEST_F(RtxSlotTableTest, aTableWithNoRowsStillHasABufferToAddress)
        {
            sync(0);
            EXPECT_NE(mTable->addressFor(FrameSlot{ 0 }), 0u);
        }

        /// A copy's sync waits for the submit that took the copy's address, and for nothing else.
        ///
        /// **The copy knows its reader; nothing beside it does.** A count of frames kept by the renderer is exact for
        /// a frame's trace and wrong for a picture the interface's own submit carried. `addressFor` stamps the copy
        /// with the value of whatever submit takes it, and `finishReads` waits for that value. Held on the queue while
        /// the other copy is asked, which waits for nothing and so returns with the submit still held; then let go
        /// under the first copy's wait, which returns once the submit has run.
        TEST_F(RtxSlotTableTest, syncingWaitsForTheSubmitThatTookTheCopysAddress)
        {
            mTable->grow(1);
            mTable->write(Row(0)).mValue = 1;
            sync(0);

            const Timeline& timeline = getDevice().getTimeline();
            Testing::HeldSubmit hold(getDevice());
            const LentCommands reader = getPool().lend(1);
            Recording reading = getPool().begin(reader[0]);
            EXPECT_NE(mTable->addressFor(FrameSlot{ 0 }), 0u);
            const std::uint64_t taken = hold.submit(std::move(reading));

            mTable->finishReads(getPool(), FrameSlot{ 1 });
            EXPECT_FALSE(timeline.hasFinished(taken)) << "the copy nothing took waited for the other's reader";

            // A wait that returned at once is told from one that waited by the submit having run when it returns.
            hold.releaseAfter(std::chrono::milliseconds(20));
            mTable->finishReads(getPool(), FrameSlot{ 0 });
            EXPECT_TRUE(timeline.hasFinished(taken)) << "the sync did not wait for the copy's reader";

            // A wait that returned early writes this over a submit the hold still keeps on the
            // queue, which is the write the assert fires on.
            mTable->write(Row(0)).mValue = 2;
            sync(0);
        }
    }
}
