#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>
#include <thread>
#include <vector>

#include <gtest/gtest.h>

#include <volk.h>

#include <apps/components_tests/rtx/support/death.hpp>
#include <apps/components_tests/rtxvulkan/support/device/harness.hpp>
#include <components/rtxvulkan/device/device.hpp>
#include <components/rtxvulkan/device/lifetime/timeline.hpp>
#include <components/rtxvulkan/device/memory/buffer.hpp>
#include <components/rtxvulkan/device/queue/commands.hpp>
#include <components/rtxvulkan/device/queue/stagingring.hpp>
#include <components/rtxvulkan/device/queue/uploads.hpp>

namespace Rtx
{
    namespace
    {
        struct RtxBatchTest : Testing::DeviceTest
        {
        };

        /// One block takes upload after upload, and a new one is taken only where the last cannot
        /// hold what is asked of it.
        ///
        /// **What a buffer apiece cost.** A cell that arrives with two hundred textures uploads four
        /// hundred times, and a `vkCreateBuffer`, `vkAllocateMemory` and `vkMapMemory` each would land on
        /// the frame the cell arrived; the bytes live as long either way, held by the batch until submit.
        ///
        /// **Appended and never rewound**, because nothing has run while a batch is recorded: a block
        /// reused inside one would have an earlier copy reading what a later upload wrote over it.
        TEST_F(RtxBatchTest, oneBlockTakesUploadAfterUploadAndAnotherOnlyWhereOneWillNotFit)
        {
            Batch batch(getPool());

            const std::vector<std::byte> hundred(100, std::byte{ 1 });
            const std::vector<std::byte> fifty(50, std::byte{ 2 });

            const DeviceTraffic before = getPool().getTraffic();
            const StagingRun first = batch.stage(hundred, StagedFor::Buffer);
            const StagingRun second = batch.stage(fifty, StagedFor::Image);

            // **Each run is counted under what it was staged for, by its own bytes** and not the sixteen its start
            // is rounded to: what the host handed the device, which is the one place every write of it passes.
            EXPECT_EQ(getPool().getTraffic().since(before),
                (DeviceTraffic{ .mBufferBytes = 100, .mImageBytes = 50, .mReadBackBytes = 0 }));

            EXPECT_EQ(first.mOffset, 0u);
            EXPECT_EQ(second.mBuffer, first.mBuffer) << "a second upload took a buffer of its own";

            // A hundred rounded up to the sixteen a copy offset has to start on.
            EXPECT_EQ(second.mOffset, 112u);

            // **An upload larger than a block stays in the block only where what is left of it holds the
            // upload**, and otherwise starts a block of its own at nought. Held against the size of the
            // block the batch was lent, because the ring is the device's and keeps every block it made: a
            // test before this one can leave a block of 36 MiB spare, larger than a block, and the upload
            // after it is held to the same rule.
            const std::vector<std::byte> past(sStagingBlock + 1, std::byte{ 3 });
            const StagingRun alone = batch.stage(past, StagedFor::Buffer);
            const StagingRun after = batch.stage(fifty, StagedFor::Buffer);

            // The fifty end at 162, and the next run starts on the sixteen after it.
            const CommandPool& pool = getPool();
            const VkDeviceSize pastStart = 176;
            const bool pastStays = pastStart + past.size() <= pool.getStaging().getSize(first.mBuffer);
            EXPECT_EQ(alone.mBuffer == first.mBuffer, pastStays) << "an upload left a block that held it, or "
                                                                    "landed in one with no room for it";
            EXPECT_EQ(alone.mOffset, pastStays ? pastStart : 0u);

            const VkDeviceSize afterStart
                = (alone.mOffset + past.size() + sStagingAlignment - 1) / sStagingAlignment * sStagingAlignment;
            const bool afterStays = afterStart + fifty.size() <= pool.getStaging().getSize(alone.mBuffer);
            EXPECT_EQ(after.mBuffer == alone.mBuffer, afterStays);
            EXPECT_EQ(after.mOffset, afterStays ? afterStart : 0u) << "an upload landed over the one before it";

            batch.flush();
        }

        /// A batch that leaves during unwinding submits nothing.
        ///
        /// **What a constructor that fails half way leaves behind.** `Texture` records the upload of its
        /// primary image and then makes a second; where that allocation throws, the unwinding destroys the
        /// image and a destructor that submitted would carry a copy naming a handle that has gone. The
        /// recording goes back to the pool instead.
        TEST_F(RtxBatchTest, aBatchAbandonedByAnExceptionSubmitsNothing)
        {
            const std::uint32_t value = 0x5eaf00d;
            const Buffer source
                = Buffer::staging(getDevice().getMakers(), sizeof(value), VK_BUFFER_USAGE_TRANSFER_SRC_BIT, "test");
            source.write(std::span(&value, 1));

            const Buffer target = Buffer::readBack(getDevice().getMakers(), sizeof(std::uint32_t),
                VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT, "test");
            *static_cast<std::uint32_t*>(target.map()) = 0;

            struct Abandoned
            {
            };

            // Outside the macro, whose arguments a comma between braces would split.
            const VkBufferCopy whole{ .srcOffset = 0, .dstOffset = 0, .size = sizeof(std::uint32_t) };

            EXPECT_THROW(
                {
                    Batch batch(getPool());

                    vkCmdCopyBuffer(batch.getCommands(), source.getHandle(), target.getHandle(), 1, &whole);

                    // A plain value thrown on purpose.
                    // NOLINTNEXTLINE(bugprone-std-exception-baseclass)
                    throw Abandoned{};
                },
                Abandoned);

            // The pool is asked for a submit of its own, so anything the batch had left behind would
            // have run by the time this returns.
            getPool().submitAndWait([](VkCommandBuffer) {});

            EXPECT_EQ(*static_cast<const std::uint32_t*>(target.map()), 0u)
                << "an abandoned batch's copy reached the device";

            // **And one abandoned on purpose**, which is what a placement that came to nothing does:
            // what it began goes back, and nothing reaches the next submit either.
            {
                Batch batch(getPool());
                vkCmdCopyBuffer(batch.getCommands(), source.getHandle(), target.getHandle(), 1, &whole);
                batch.abandon();
            }
            getPool().submitAndWait([](VkCommandBuffer) {});

            EXPECT_EQ(*static_cast<const std::uint32_t*>(target.map()), 0u) << "a batch given up on still ran";

            // **And a one-off whose recording throws** goes back to the pool as the batch's does, takes no
            // staging, and is the next buffer a one-off records into.
            const std::size_t blocks = getPool().getStaging().getBlockCount();
            VkCommandBuffer thrown = VK_NULL_HANDLE;
            EXPECT_THROW(getPool().submitAndWait([&](VkCommandBuffer commands) {
                thrown = commands;
                vkCmdCopyBuffer(commands, source.getHandle(), target.getHandle(), 1, &whole);
                // On a condition the compiler cannot decide, or MSVC calls the flush after the
                // record unreachable, and its warning is an error.
                if (commands != VK_NULL_HANDLE)
                    // A plain value thrown on purpose.
                    // NOLINTNEXTLINE(bugprone-std-exception-baseclass)
                    throw Abandoned{};
            }),
                Abandoned);
            VkCommandBuffer next = VK_NULL_HANDLE;
            getPool().submitAndWait([&](VkCommandBuffer commands) { next = commands; });

            EXPECT_EQ(next, thrown) << "the thrown one-off's buffer was not given back";
            EXPECT_EQ(getPool().getStaging().getBlockCount(), blocks);
            EXPECT_EQ(*static_cast<const std::uint32_t*>(target.map()), 0u) << "a thrown one-off's copy ran";
        }

        /// **A lent buffer is taken again only once a submit made after its owner ended has run**: given
        /// back at once, a ring's buffer could reach the next caller while a frame still ran it.
        TEST_F(RtxBatchTest, aLentBufferIsTakenAgainOnlyOnceASubmitAfterItsEndHasRun)
        {
            CommandPool& pool = getPool();
            VkCommandBuffer ended = VK_NULL_HANDLE;
            {
                const LentCommands lent = pool.lend(1);
                ASSERT_EQ(lent.size(), 1u);
                ended = lent[0];
            }

            const LentCommands before = pool.lend(1);
            EXPECT_NE(before[0], ended) << "lent again before any submit after its end had run";

            // The one-off takes a buffer and gives it back after its wait, and the wait gives back
            // what retired under its value: the ended buffer, ahead of the one-off's own.
            pool.submitAndWait([](VkCommandBuffer) {});
            const LentCommands after = pool.lend(2);
            EXPECT_TRUE(after[0] == ended || after[1] == ended) << "not given back once a submit after its end ran";
        }

        /// **What the pool gives back on an idle queue is nothing a recording still holds**: the
        /// graveyard's and the allocator's idle collects lean on no recording being open beside them.
        TEST_F(RtxBatchTest, anIdleCollectBesideAnOpenRecordingIsAContractBroken)
        {
            getDevice().getPool().waitIdle();
            const LentCommands lent = getPool().lend(1);
            Recording open = getPool().begin(lent[0]);
            Testing::expectAssertDies(
                [&] { getDevice().getPool().collectIdle(); }, "command buffers given back while a recording is open");
            std::move(open).end();
        }

        /// **The pool and the clock are the device's thread's**: a compile hand holds the same `const Device&`, and a
        /// command buffer taken or a wait made from one dies where it is made, where it was a race on an externally
        /// synchronized pool and on what a wait left behind.
        TEST_F(RtxBatchTest, aCommandBufferTakenOrAWaitMadeOffTheDevicesThreadDies)
        {
            Testing::expectAssertDies([&] { std::jthread([&] { static_cast<void>(getPool().lend(1)); }).join(); },
                "a member touched from the wrong thread");
            Testing::expectAssertDies([&] { std::jthread([&] { getDevice().getPool().waitIdle(); }).join(); },
                "a member touched from the wrong thread");

            // And on the device's own, neither is anything.
            static_cast<void>(getPool().lend(1));
            getDevice().getPool().waitIdle();
        }

        /// A staged write names its destination for the submit the batch rides.
        ///
        /// **The other way a table is written on the queue**, the one an arrival's rows take into the
        /// first copy of the skin tables: a placement then writes that copy from the host, and unnamed,
        /// the staged copy and the host write would be two writers nobody had ordered.
        TEST_F(RtxBatchTest, aStagedWriteNamesItsDestination)
        {
            const Buffer target = Buffer::readBack(getDevice().getMakers(), sizeof(std::uint32_t),
                VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT, "test");
            *static_cast<std::uint32_t*>(target.map()) = 0;

            const std::uint32_t staged = 0xf00d;
            Batch batch(getPool());
            Uploads uploads(batch);
            uploads.write(target, 0, std::span<const std::uint32_t>(&staged, 1));
            uploads.order();

            EXPECT_EQ(target.getNamedUntil(), getDevice().getTimeline().getNext())
                << "the staged copy's destination was not named";

            batch.flush();
            EXPECT_TRUE(target.isIdle()) << "the batch was waited for";
            EXPECT_EQ(*static_cast<const std::uint32_t*>(target.map()), staged);
        }

        /// A block a batch gave back is the next batch's, once the submit that read it has run —
        /// and not before: a batch handed over and not yet carried is still going to be read.
        ///
        /// **What a block per batch cost**: an arrival's staging and its graveyard destruction a frame later
        /// would be a `vkCreateBuffer` and a bind per cell crossing for bytes alive as long either way. The
        /// ring settles at the busiest stretch, here two batches in flight at once, and allocates nothing after.
        TEST_F(RtxBatchTest, aBlockGivenBackIsTakenAgainOnceTheSubmitThatReadItHasRun)
        {
            CommandPool& pool = getPool();
            const Buffer target
                = Buffer::readBack(getDevice().getMakers(), 64, VK_BUFFER_USAGE_TRANSFER_DST_BIT, "test");
            const std::vector<std::byte> some(64, std::byte{ 1 });
            const auto blocks = [&] { return pool.getStaging().getBlockCount(); };

            // A copy out of a block, so the batch has something to carry: a block is read by the
            // submit the batch rides, and a batch that recorded nothing rides none.
            const auto copyOut = [&](Batch& batch) {
                Uploads uploads(batch);
                uploads.write(target, 0, std::span(some));
                uploads.order();
            };

            // The pool is the device's and every test before this one left blocks in it, so every
            // free one is taken first, by batches handed over and not carried, until one is made:
            // from here on every block is still to be read.
            const std::size_t had = blocks();
            while (blocks() == had)
            {
                Batch taking(pool);
                copyOut(taking);
                taking.defer();
            }
            const std::size_t full = blocks();

            {
                Batch beside(pool);
                copyOut(beside);
                beside.defer();
            }
            EXPECT_EQ(blocks(), full + 1) << "a block still to be read was taken again";

            // Carried and waited for, so every block is free again, and a batch after the busiest
            // stretch makes none however many times it comes.
            pool.finishDeferred();
            for (std::int32_t round = 0; round < 3; ++round)
            {
                Batch again(pool);
                copyOut(again);
                again.flush();
            }
            EXPECT_EQ(blocks(), full + 1) << "a batch after the busiest stretch allocated";
        }

        /// **A trim lets go of the free blocks past what it keeps, smallest kept**, and a block made after
        /// takes a place one let go of. Three standard blocks and one of twenty megabytes, free once the
        /// batch ran, against a keep of two standard blocks: the two smallest stay. A batch of the two
        /// standard sizes after takes the two kept and makes none; one needing a third makes one into a
        /// place let go of, so the count is one more and not two.
        TEST_F(RtxBatchTest, aTrimLetsGoOfTheFreeBlocksPastWhatItKeeps)
        {
            CommandPool& pool = getPool();
            const auto blocks = [&] { return pool.getStaging().getBlockCount(); };

            // From a queue run dry, so every block a test before left retiring is free and the trim
            // lets go of it: a block still retiring is one no trim reaches, and freed by a later
            // submit it was a block the counts below never expected.
            getDevice().getPool().waitIdle();
            getDevice().getPool().collectIdle();
            pool.getStaging().trim(0);
            ASSERT_EQ(blocks(), 0u) << "a block outlived a trim of everything on an idle queue";

            // A recording opened, so the flush is a submit the blocks are read until: a batch that
            // recorded nothing rides none, and its blocks wait for whatever submit comes next.
            const auto stage = [&](const std::initializer_list<VkDeviceSize> sizes) {
                Batch batch(pool);
                static_cast<void>(batch.getCommands());
                for (const VkDeviceSize size : sizes)
                    static_cast<void>(batch.reserve(size, StagedFor::Buffer));
                batch.flush();
            };
            stage({ sStagingBlock, sStagingBlock, sStagingBlock, 20 << 20 });
            ASSERT_EQ(blocks(), 4u) << "the batch did not take a block per run";

            pool.getStaging().trim(2 * sStagingBlock);
            EXPECT_EQ(blocks(), 2u) << "the trim kept more or fewer than the two smallest";

            stage({ sStagingBlock, sStagingBlock });
            EXPECT_EQ(blocks(), 2u) << "a batch the kept blocks hold made one";

            stage({ sStagingBlock, sStagingBlock, sStagingBlock });
            EXPECT_EQ(blocks(), 3u) << "a third block was not made, or not into a place let go of";

            // **A shed lets go of one free block a call, the largest, once it has cooled, while the
            // ring holds more than it keeps.** Three standard blocks and a twenty-megabyte one,
            // against two standard blocks kept: nothing goes while they are freshly given back;
            // cooled, the large one goes first, then one standard block, and the two left are what
            // is kept, which a shed leaves.
            pool.getStaging().trim(0);
            stage({ sStagingBlock, sStagingBlock, sStagingBlock, 20 << 20 });
            ASSERT_EQ(blocks(), 4u);
            getDevice().getPool().waitIdle();
            getDevice().getPool().collectIdle();
            const std::uint64_t now = getDevice().getTimeline().getKnownFinished();
            pool.getStaging().shed(2 * sStagingBlock, now);
            EXPECT_EQ(blocks(), 4u) << "a block shed before it cooled";
            const std::uint64_t cooled = now + sStagingIdleSubmits;
            pool.getStaging().shed(2 * sStagingBlock, cooled);
            EXPECT_EQ(blocks(), 3u) << "a shed let go of more or less than one block";
            stage({ 20 << 20 });
            EXPECT_EQ(blocks(), 4u) << "a run past the blocks left made one of its own";
            getDevice().getPool().waitIdle();
            getDevice().getPool().collectIdle();
            const std::uint64_t later = getDevice().getTimeline().getKnownFinished() + sStagingIdleSubmits;
            pool.getStaging().shed(2 * sStagingBlock, later);
            pool.getStaging().shed(2 * sStagingBlock, later);
            EXPECT_EQ(blocks(), 2u);
            pool.getStaging().shed(2 * sStagingBlock, later);
            EXPECT_EQ(blocks(), 2u) << "a shed let go of what the ring keeps";
        }

        /// **A block an idle queue frees cools from what the timeline has passed, not from the value it was freed
        /// through**: an idle queue frees everything, through a value past every submit, and a block stamped with that
        /// value read as cooled at once, so the frame after a crossing gave back the staging the next arrival took
        /// again. Given back under five and freed through everything as of seven, it stays for `sStagingIdleSubmits`
        /// less one after seven, and goes at `sStagingIdleSubmits` after.
        TEST_F(RtxBatchTest, aBlockAnIdleQueueFreesCoolsFromWhatTheTimelineHasPassed)
        {
            StagingRing ring;
            const std::size_t block = ring.take(getDevice().getMakers(), 1);
            ring.give(block, 5);
            ring.releaseThrough(std::numeric_limits<std::uint64_t>::max(), 7);
            ASSERT_EQ(ring.getBlockCount(), 1u);

            ring.shed(0, 7 + sStagingIdleSubmits - 1);
            EXPECT_EQ(ring.getBlockCount(), 1u) << "a block shed before it cooled";
            ring.shed(0, 7 + sStagingIdleSubmits);
            EXPECT_EQ(ring.getBlockCount(), 0u) << "a cooled block stayed";
        }
    }
}
