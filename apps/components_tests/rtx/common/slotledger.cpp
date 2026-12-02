#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <tuple>
#include <vector>

#include <gtest/gtest.h>

#include <apps/components_tests/rtx/support/death.hpp>
#include <components/rtx/common/deviceepoch.hpp>
#include <components/rtx/common/slotledger.hpp>

namespace Rtx
{
    namespace
    {
        constexpr std::uint64_t sKiB = 1024;
        constexpr std::uint64_t sMiB = 1024 * sKiB;
        constexpr ArenaIndex sImages{ 0 };
        constexpr ArenaIndex sBuffers{ 1 };

        /// Images and buffers in two arenas, as a driver that gives them two memory types has them.
        SlotLayout twoArenas()
        {
            SlotLayout layout;
            layout.mArenaOf = { sImages, sBuffers };
            return layout;
        }

        constexpr DeviceEpoch epoch(const std::uint64_t value)
        {
            return DeviceEpoch{ .mValue = value };
        }

        /// A chunk asked and arrived.
        BlockIndex chunkOf(SlotLedger& ledger, const ArenaIndex arena)
        {
            const BlockIndex chunk = ledger.askChunk(arena);
            ledger.blockArrived(chunk);
            return chunk;
        }

        /// **A stride is the size rounded up a ladder of eight steps an octave, in units of 256 bytes, then up to its
        /// alignment**: one byte and 256 are a unit; 257 two; eight units are exact and nine too, the ladder's first
        /// octave counting a unit a step; seventeen units round up to eighteen, a step of two; 4097 units, past 4096,
        /// to 4608, a step of 512, 11% over; 300 bytes at an alignment of 4096 are 4096. At each step, a byte past it
        /// is the next.
        TEST(RtxSlotLedgerTest, aStrideIsTheSizeRoundedUpTheLadderThenTheAlignment)
        {
            const SlotLayout layout;
            EXPECT_EQ(SlotLedger::strideFor(layout, 1, 1), 256u);
            EXPECT_EQ(SlotLedger::strideFor(layout, 256, 1), 256u);
            EXPECT_EQ(SlotLedger::strideFor(layout, 257, 1), 512u);
            EXPECT_EQ(SlotLedger::strideFor(layout, 8 * 256, 1), 8u * 256);
            EXPECT_EQ(SlotLedger::strideFor(layout, 8 * 256 + 1, 1), 9u * 256);
            EXPECT_EQ(SlotLedger::strideFor(layout, 16 * 256 + 1, 1), 18u * 256);
            EXPECT_EQ(SlotLedger::strideFor(layout, 18 * 256, 1), 18u * 256);
            EXPECT_EQ(SlotLedger::strideFor(layout, 18 * 256 + 1, 1), 20u * 256);
            EXPECT_EQ(SlotLedger::strideFor(layout, 4097 * 256, 1), 4608u * 256);
            EXPECT_EQ(SlotLedger::strideFor(layout, 300, 4096), 4096u);
            EXPECT_EQ(SlotLedger::strideFor(layout, 0, 1), 256u) << "nothing still takes a unit";
        }

        /// **A class is its kind and its stride, and its tier and slots a slab follow from the stride**: 512 KiB is
        /// small, eight to a 4 MiB slab; a byte more rounds to 576 KiB, medium, 113 to a 64 MiB chunk; 8 MiB is medium,
        /// eight a chunk; a byte past it is large, a block of its own. The same size and kind is one class, another
        /// kind another, and each kind's class stands in its own arena.
        TEST(RtxSlotLedgerTest, aClassIsItsKindAndStrideAndItsTierFollows)
        {
            SlotLedger ledger(twoArenas());
            const ClassIndex small = ledger.classOf(SlotKind::Image, 512 * sKiB, 1);
            EXPECT_EQ(ledger.getTier(small), SlabTier::Small);
            EXPECT_EQ(ledger.getSlotsPerSlab(small), 8u);

            const ClassIndex justMedium = ledger.classOf(SlotKind::Image, 512 * sKiB + 1, 1);
            EXPECT_EQ(ledger.getStrideBytes(justMedium), 576 * sKiB);
            EXPECT_EQ(ledger.getTier(justMedium), SlabTier::Medium);
            EXPECT_EQ(ledger.getSlotsPerSlab(justMedium), 113u);

            const ClassIndex medium = ledger.classOf(SlotKind::Image, 8 * sMiB, 1);
            EXPECT_EQ(ledger.getTier(medium), SlabTier::Medium);
            EXPECT_EQ(ledger.getSlotsPerSlab(medium), 8u);

            const ClassIndex large = ledger.classOf(SlotKind::Image, 8 * sMiB + 1, 1);
            EXPECT_EQ(ledger.getTier(large), SlabTier::Large);
            EXPECT_EQ(ledger.getSlotsPerSlab(large), 1u);

            EXPECT_EQ(ledger.classOf(SlotKind::Image, 500 * sKiB, 1), small) << "the same stride";
            const ClassIndex buffer = ledger.classOf(SlotKind::Buffer, 512 * sKiB, 1);
            EXPECT_NE(buffer, small);
            EXPECT_EQ(ledger.getArena(small), sImages);
            EXPECT_EQ(ledger.getArena(buffer), sBuffers);
            EXPECT_EQ(ledger.getClassCount(), 5u);
        }

        /// **A reserve fills the fullest slab, and a slab goes back to the pool as its last slot is collected**: a
        /// class of sixteen slots a slab. Seventeen reserved fill one slab and open a second, slot 0 of each first, at
        /// offsets of its stride into its place. Committed and retired at epoch 5, nothing is free at epoch 4; at 5 all
        /// are, both slabs return and the chunk is free again. A slot freed in the first slab while the second has
        /// room sends the next reserve to the fuller first.
        TEST(RtxSlotLedgerTest, aReserveFillsTheFullestSlabAndASlabReturnsAsItsLastSlotIsCollected)
        {
            SlotLedger ledger(twoArenas());
            const ClassIndex of = ledger.classOf(SlotKind::Image, 256 * sKiB, 1);
            ASSERT_EQ(ledger.getSlotsPerSlab(of), 16u);
            EXPECT_FALSE(ledger.hasRoom(of)) << "no chunk";
            const BlockIndex chunk = chunkOf(ledger, sImages);
            EXPECT_EQ(ledger.freeChunk(sImages), std::optional<BlockIndex>(chunk));
            ASSERT_TRUE(ledger.hasRoom(of));

            std::vector<Slot> slots;
            slots.reserve(17);
            for (std::uint32_t at = 0; at < 17; ++at)
                slots.push_back(ledger.reserve(of, SlotOwner{ at }));
            EXPECT_EQ(slots[0].mAt, 0u);
            EXPECT_EQ(slots[15].mAt, 15u);
            EXPECT_EQ(slots[16].mAt, 0u);
            EXPECT_NE(slots[16].mSlab, slots[0].mSlab);
            EXPECT_EQ(ledger.getOffsetOf(slots[15]), 15 * 256 * sKiB);
            EXPECT_EQ(ledger.getOffsetOf(slots[16]), 4 * sMiB) << "the chunk's second slab";
            EXPECT_EQ(ledger.getBlockOf(slots[16]), chunk);
            EXPECT_EQ(ledger.getOwnerOf(slots[7]), SlotOwner{ 7 });
            EXPECT_EQ(ledger.freeChunk(sImages), std::nullopt);

            ledger.commit(slots[3]);
            ledger.leave(slots[3]);
            ledger.retire(slots[3], epoch(2));
            ledger.collect(epoch(2));
            EXPECT_EQ(ledger.reserve(of, SlotOwner{ 99 }), slots[3]) << "the fuller slab first";

            for (const Slot slot : slots)
                ledger.commit(slot);
            for (const Slot slot : slots)
            {
                ledger.leave(slot);
                ledger.retire(slot, epoch(5));
            }
            ledger.collect(epoch(4));
            EXPECT_EQ(ledger.count().mSlotsRetiring, 17u);
            EXPECT_EQ(ledger.count().mSlotsLive, 0u);
            ledger.collect(epoch(5));
            const SlotCounts counts = ledger.count();
            EXPECT_EQ(counts.mSlotsRetiring, 0u);
            EXPECT_EQ(counts.mSlabsInClass, 0u);
            EXPECT_EQ(counts.mSlabsFree, 16u);
            EXPECT_EQ(ledger.freeChunk(sImages), std::optional<BlockIndex>(chunk));
            EXPECT_TRUE(ledger.isConsistent());
        }

        /// **A medium class takes a whole chunk and gives it back; a large class a block of its own, which may be
        /// refused**: a medium slot takes the one free chunk, and a small class then has no room; freed, the chunk is
        /// free again. A large block asked, refused, is gone and its class still has no room; asked again and arrived,
        /// one slot stands in it, and freed, the block is free to give back.
        TEST(RtxSlotLedgerTest, aMediumClassTakesAChunkAndALargeOneABlockThatMayBeRefused)
        {
            SlotLedger ledger(twoArenas());
            const ClassIndex medium = ledger.classOf(SlotKind::Image, 4 * sMiB, 1);
            const ClassIndex small = ledger.classOf(SlotKind::Image, 4 * sKiB, 1);
            const BlockIndex chunk = chunkOf(ledger, sImages);
            const Slot slot = ledger.reserve(medium, SlotOwner{ 1 });
            EXPECT_EQ(ledger.getBlockOf(slot), chunk);
            EXPECT_EQ(ledger.getOffsetOf(slot), 0u);
            EXPECT_FALSE(ledger.hasRoom(small)) << "the chunk is the medium slab's";
            EXPECT_TRUE(ledger.hasRoom(medium)) << "fifteen more slots in its slab";
            ledger.unreserve(slot);
            EXPECT_EQ(ledger.freeChunk(sImages), std::optional<BlockIndex>(chunk));
            EXPECT_TRUE(ledger.hasRoom(small));

            const ClassIndex large = ledger.classOf(SlotKind::Image, 20 * sMiB, 1);
            EXPECT_EQ(ledger.getChunkCount(sImages), 1u);
            EXPECT_EQ(ledger.getLargeBlockCount(large), 0u);
            const BlockIndex refused = ledger.askLarge(large);
            EXPECT_EQ(ledger.getLargeBlockCount(large), 1u) << "asked counts";
            EXPECT_EQ(ledger.getChunkCount(sImages), 1u) << "a large block is no chunk";
            EXPECT_EQ(ledger.getBlockBytes(refused), 20 * sMiB);
            EXPECT_EQ(ledger.count().mBlocksAsked, 1u);
            EXPECT_FALSE(ledger.hasRoom(large)) << "asked is not arrived";
            ledger.blockRefused(refused);
            EXPECT_EQ(ledger.count().mBlocksAsked, 0u);
            EXPECT_EQ(ledger.getLargeBlockCount(large), 0u) << "refused is gone";
            EXPECT_FALSE(ledger.hasRoom(large));

            const BlockIndex block = ledger.askLarge(large);
            EXPECT_EQ(block, refused) << "the row of a block refused is named again";
            ledger.blockArrived(block);
            ASSERT_TRUE(ledger.hasRoom(large));
            EXPECT_EQ(ledger.freeLargeBlock(large), std::optional<BlockIndex>(block));
            const Slot one = ledger.reserve(large, SlotOwner{ 2 });
            EXPECT_EQ(ledger.getBlockOf(one), block);
            EXPECT_FALSE(ledger.hasRoom(large));
            EXPECT_EQ(ledger.freeLargeBlock(large), std::nullopt) << "a block a slot stands in";
            ledger.commit(one);
            ledger.leave(one);
            ledger.retire(one, epoch(1));
            ledger.collect(epoch(1));
            EXPECT_TRUE(ledger.hasRoom(large)) << "its block emptied is its class's again";
            ledger.blockReleased(chunk);
            EXPECT_EQ(ledger.getChunkCount(sImages), 0u);
            EXPECT_EQ(ledger.freeChunk(sImages), std::nullopt) << "a block of a class's own is no chunk";
            EXPECT_EQ(ledger.freeLargeBlock(large), std::optional<BlockIndex>(block));
            ledger.blockReleased(block);
            EXPECT_EQ(ledger.getLargeBlockCount(large), 0u);
            EXPECT_EQ(ledger.count().mBlocksHeld, 0u);
            EXPECT_TRUE(ledger.isConsistent());
        }

        /// **A drain is of what holds the fewest live bytes and fits elsewhere, and takes no new slot**: two chunks
        /// full of small slabs of one class, sixteen 256 KiB slots a slab, one chunk filled whole and the other's first
        /// slab holding three; nine slots freed across the full chunk's slabs give the three room. A small slab wanted
        /// with none free drains the one of three, 768 KiB, which then takes no reserve; its three move to slots of
        /// the full chunk, the old retired, and once collected the slab is free. **While it waits for that collect,
        /// its slots all moved, another slab wanted is answered pending and nothing more is marked.** A whole chunk
        /// wanted drains the chunk whose content fits the other's free room.
        TEST(RtxSlotLedgerTest, aDrainIsOfTheFewestLiveBytesThatFitElsewhereAndTakesNoSlot)
        {
            SlotLayout layout = twoArenas();
            layout.mChunkBytes = 8 * sMiB;
            layout.mMediumStrideBytesMost = sMiB;
            SlotLedger ledger(layout);
            const ClassIndex of = ledger.classOf(SlotKind::Image, 256 * sKiB, 1);
            const BlockIndex full = chunkOf(ledger, sImages);
            std::vector<Slot> held;
            held.reserve(32);
            for (std::uint32_t at = 0; at < 32; ++at)
                held.push_back(ledger.reserve(of, SlotOwner{ at }));
            const BlockIndex other = chunkOf(ledger, sImages);
            std::vector<Slot> few;
            few.reserve(3);
            for (std::uint32_t at = 0; at < 3; ++at)
                few.push_back(ledger.reserve(of, SlotOwner{ 100 + at }));
            for (const Slot slot : held)
                ledger.commit(slot);
            for (const Slot slot : few)
                ledger.commit(slot);
            for (std::size_t at = 0; at < 9; ++at)
            {
                ledger.leave(held[at * 3]);
                ledger.retire(held[at * 3], epoch(1));
            }
            ledger.collect(epoch(1));
            ASSERT_EQ(ledger.getBlockOf(few[0]), other);

            EXPECT_EQ(ledger.drainFor(sImages, SlabTier::Small, OwnerSet{}), DrainAnswer::None)
                << "a free slab stands in the other chunk";
            const ClassIndex filler = ledger.classOf(SlotKind::Image, 128 * sKiB, 1);
            const Slot fills = ledger.reserve(filler, SlotOwner{ 500 });
            ledger.commit(fills);
            ASSERT_EQ(ledger.getBlockOf(fills), other);
            ASSERT_EQ(ledger.count().mSlabsFree, 0u);

            // **A drain holds no slot of an owner nobody moves**: owners with bits 5 and 6 pinned, the three (100 to
            // 102) are, and the drain is of the full chunk's first slab, ten live of sixteen, which fit the second's
            // three free slots and the three's slab's thirteen. Given up, and no owner pinned, **a drain takes a slab
            // whoever owns its slots**: the three's, the fewest bytes.
            constexpr std::array<std::uint32_t, 1> sixtyFour{ 0x60u };
            ASSERT_EQ(ledger.drainFor(sImages, SlabTier::Small, OwnerSet{ .mMask = 0x60u, .mValues = sixtyFour }),
                DrainAnswer::Started);
            EXPECT_EQ(ledger.nextToMove(), std::optional(held[1])) << "the first slab's first live slot";
            EXPECT_EQ(ledger.drainFor(sImages, SlabTier::Small, OwnerSet{}), DrainAnswer::Pending)
                << "a second drain started beside one still moving";
            EXPECT_EQ(ledger.count().mSlabsDraining, 1u);
            ledger.abandonDrain(held[1]);

            ASSERT_EQ(ledger.drainFor(sImages, SlabTier::Small, OwnerSet{}), DrainAnswer::Started);
            EXPECT_EQ(ledger.count().mSlabsDraining, 1u);
            const std::optional<Slot> next = ledger.nextToMove();
            ASSERT_TRUE(next.has_value());
            EXPECT_EQ(*next, few[0]);
            EXPECT_EQ(ledger.getOwnerOf(*next), SlotOwner{ 100 });

            // **A hand-over asks for the next slot of its own owners**, past another's: the second of the three for
            // owner 101, the first for 100 or 102, and nothing for an owner the drain holds no slot of or for none.
            constexpr std::array<std::uint32_t, 1> second{ 101 };
            constexpr std::array<std::uint32_t, 2> outer{ 102, 100 };
            constexpr std::array<std::uint32_t, 1> elsewhere{ 5 };
            EXPECT_EQ(ledger.nextToMove(OwnerSet{ .mMask = ~0u, .mValues = second }), std::optional(few[1]));
            EXPECT_EQ(ledger.nextToMove(OwnerSet{ .mMask = ~0u, .mValues = outer }), std::optional(few[0]));
            EXPECT_EQ(ledger.nextToMove(OwnerSet{ .mMask = ~0u, .mValues = elsewhere }), std::nullopt);
            EXPECT_EQ(ledger.nextToMove(OwnerSet{}), std::nullopt);

            // **A drain whose class lost its room elsewhere is given up**: the full chunk's nine free slots taken, the
            // three have nowhere to go but their own slab's thirteen, which the drain closed to the class. Given up,
            // those thirteen are the class's again; the nine given back, the same slab drains once more.
            std::vector<Slot> taking;
            taking.reserve(9);
            for (std::uint32_t at = 0; at < 9; ++at)
            {
                taking.push_back(ledger.reserve(of, SlotOwner{ 200 + at }));
                EXPECT_EQ(ledger.getBlockOf(taking.back()), full);
            }
            EXPECT_FALSE(ledger.hasRoom(of)) << "a draining slab's free slots are no class's";
            ledger.abandonDrain(*next);
            EXPECT_EQ(ledger.count().mSlabsDraining, 0u);
            EXPECT_TRUE(ledger.hasRoom(of)) << "the given-up slab's thirteen";
            EXPECT_TRUE(ledger.isConsistent());
            for (const Slot slot : taking)
                ledger.unreserve(slot);
            ASSERT_EQ(ledger.drainFor(sImages, SlabTier::Small, OwnerSet{}), DrainAnswer::Started);

            // **A slot left is not moved again** before the epoch it is read in is known: each of the three is the
            // next to move once, and once all three left, nothing is, nor must a drain move them.
            for (const Slot slot : few)
            {
                EXPECT_EQ(ledger.nextToMove(), slot);
                const Slot to = ledger.reserve(of, ledger.getOwnerOf(slot));
                EXPECT_EQ(ledger.getBlockOf(to), full) << "a draining slab takes no new slot";
                ledger.commit(to);
                ledger.leave(slot);
            }
            EXPECT_EQ(ledger.nextToMove(), std::nullopt) << "what leaves moves by itself";
            EXPECT_EQ(ledger.count().mSlotsRetiring, 3u) << "a slot leaving counted as retiring";
            EXPECT_EQ(ledger.drainFor(sImages, SlabTier::Small, OwnerSet{}), DrainAnswer::Pending)
                << "its room comes at the collect";
            EXPECT_EQ(ledger.count().mSlabsDraining, 1u) << "another slab marked beside one whose slots all moved";
            for (const Slot slot : few)
                ledger.retire(slot, epoch(2));
            ledger.collect(epoch(2));
            EXPECT_EQ(ledger.count().mSlabsDraining, 0u);
            EXPECT_EQ(ledger.count().mSlabsFree, 1u);
            EXPECT_TRUE(ledger.isConsistent());

            // No chunk empties: the full one's two slabs want two free slabs elsewhere and one stands, and the other's
            // filler has no room of its class outside it.
            EXPECT_EQ(ledger.drainFor(sImages, SlabTier::Medium, OwnerSet{}), DrainAnswer::None);
            EXPECT_EQ(ledger.count().mSlabsDraining, 0u);
        }

        /// **A slab holding a reserved slot is no drain's**: one 8 MiB chunk of two slabs of 256 KiB slots, the first
        /// left with one slot reserved and one live, the second holding ten. The first holds the fewer bytes, and the
        /// drain is of the second all the same, whose ten fit the first's fourteen free: the reserved slot is what
        /// the hand-over being issued is yet to write. Committed, and that drain given up, the first is the drain.
        TEST(RtxSlotLedgerTest, aSlabHoldingAReservedSlotIsNoDrains)
        {
            SlotLayout layout = twoArenas();
            layout.mChunkBytes = 8 * sMiB;
            layout.mMediumStrideBytesMost = sMiB;
            SlotLedger ledger(layout);
            const ClassIndex of = ledger.classOf(SlotKind::Image, 256 * sKiB, 1);
            chunkOf(ledger, sImages);
            std::vector<Slot> slots;
            slots.reserve(26);
            for (std::uint32_t at = 0; at < 26; ++at)
                slots.push_back(ledger.reserve(of, SlotOwner{ at }));
            for (std::size_t at = 1; at < slots.size(); ++at)
                ledger.commit(slots[at]);
            for (std::size_t at = 2; at < 16; ++at)
            {
                ledger.leave(slots[at]);
                ledger.retire(slots[at], epoch(1));
            }
            ledger.collect(epoch(1));
            ASSERT_NE(slots[16].mSlab, slots[0].mSlab);

            ASSERT_EQ(ledger.drainFor(sImages, SlabTier::Small, OwnerSet{}), DrainAnswer::Started);
            EXPECT_EQ(ledger.nextToMove(), std::optional(slots[16])) << "the slab of the reserved slot drained";
            ledger.abandonDrain(slots[16]);
            ledger.commit(slots[0]);
            ASSERT_EQ(ledger.drainFor(sImages, SlabTier::Small, OwnerSet{}), DrainAnswer::Started);
            EXPECT_EQ(ledger.nextToMove(), std::optional(slots[0]));
            EXPECT_TRUE(ledger.isConsistent());
        }

        /// **A whole chunk drains where its content fits the free slots of its classes elsewhere and the free slabs of
        /// the other chunks**: two 8 MiB chunks of 256 KiB slots, the first full but for two freed slots, the second
        /// holding two. The second's two fit the first's two free slots, 512 KiB; the first's thirty want a slab beside
        /// the second's fourteen free slots, which the second's free slab gives, 7.5 MiB. The second drains, all its
        /// slabs, and takes no slot.
        TEST(RtxSlotLedgerTest, aWholeChunkDrainsWhereItsContentFitsElsewhere)
        {
            SlotLayout layout = twoArenas();
            layout.mChunkBytes = 8 * sMiB;
            layout.mMediumStrideBytesMost = sMiB;
            SlotLedger ledger(layout);
            const ClassIndex of = ledger.classOf(SlotKind::Image, 256 * sKiB, 1);
            const ClassIndex medium = ledger.classOf(SlotKind::Image, sMiB, 1);
            chunkOf(ledger, sImages);
            std::vector<Slot> first;
            first.reserve(32);
            for (std::uint32_t at = 0; at < 32; ++at)
                first.push_back(ledger.reserve(of, SlotOwner{ at }));
            const BlockIndex second = chunkOf(ledger, sImages);
            std::vector<Slot> two{ ledger.reserve(of, SlotOwner{ 40 }), ledger.reserve(of, SlotOwner{ 41 }) };
            for (const Slot slot : first)
                ledger.commit(slot);
            for (const Slot slot : two)
                ledger.commit(slot);
            ledger.leave(first[0]);
            ledger.retire(first[0], epoch(1));
            ledger.leave(first[20]);
            ledger.retire(first[20], epoch(1));
            ledger.collect(epoch(1));
            ASSERT_FALSE(ledger.hasRoom(medium));

            ASSERT_EQ(ledger.drainFor(sImages, SlabTier::Medium, OwnerSet{}), DrainAnswer::Started);
            EXPECT_EQ(ledger.count().mSlabsDraining, 1u);
            EXPECT_EQ(ledger.nextToMove(), std::optional(two[0])) << "the chunk of the fewer live bytes";
            EXPECT_EQ(ledger.drainFor(sImages, SlabTier::Medium, OwnerSet{}), DrainAnswer::Pending);
            for (const Slot slot : two)
            {
                const Slot to = ledger.reserve(of, ledger.getOwnerOf(slot));
                EXPECT_NE(ledger.getBlockOf(to), second);
                ledger.commit(to);
                ledger.leave(slot);
                ledger.retire(slot, epoch(2));
            }
            ledger.collect(epoch(2));
            EXPECT_TRUE(ledger.hasRoom(medium)) << "the chunk emptied";
            EXPECT_TRUE(ledger.isConsistent());
        }

        /// **A chunk's slabs of one class are weighed together**: two 8 MiB chunks of 256 KiB slots, the first's two
        /// slabs left with three live each, the second full but for four. Each of the first's slabs alone fits those
        /// four and the two together do not, six into four with no free slab to open: no chunk drains, where the
        /// first was marked and its drain given up after four moves. Two more freed in the second, the six fit, and
        /// the first drains, the fewer bytes of the two that could.
        TEST(RtxSlotLedgerTest, aChunksSlabsOfOneClassAreWeighedTogether)
        {
            SlotLayout layout = twoArenas();
            layout.mChunkBytes = 8 * sMiB;
            layout.mMediumStrideBytesMost = sMiB;
            SlotLedger ledger(layout);
            const ClassIndex of = ledger.classOf(SlotKind::Image, 256 * sKiB, 1);
            const BlockIndex first = chunkOf(ledger, sImages);
            std::vector<Slot> slots;
            slots.reserve(64);
            for (std::uint32_t at = 0; at < 32; ++at)
                slots.push_back(ledger.reserve(of, SlotOwner{ at }));
            chunkOf(ledger, sImages);
            for (std::uint32_t at = 32; at < 64; ++at)
                slots.push_back(ledger.reserve(of, SlotOwner{ at }));
            for (const Slot slot : slots)
                ledger.commit(slot);
            ASSERT_EQ(ledger.getBlockOf(slots[31]), first);
            ASSERT_NE(ledger.getBlockOf(slots[32]), first);
            const auto free = [&](const std::size_t at) {
                ledger.leave(slots[at]);
                ledger.retire(slots[at], epoch(1));
            };
            for (std::size_t at = 3; at < 16; ++at)
                free(at);
            for (std::size_t at = 19; at < 32; ++at)
                free(at);
            for (std::size_t at = 32; at < 36; ++at)
                free(at);
            ledger.collect(epoch(1));

            EXPECT_EQ(ledger.drainFor(sImages, SlabTier::Medium, OwnerSet{}), DrainAnswer::None);
            EXPECT_EQ(ledger.count().mSlabsDraining, 0u);

            free(36);
            free(37);
            ledger.collect(epoch(1));
            ASSERT_EQ(ledger.drainFor(sImages, SlabTier::Medium, OwnerSet{}), DrainAnswer::Started);
            EXPECT_EQ(ledger.count().mSlabsDraining, 2u);
            EXPECT_EQ(ledger.nextToMove(), std::optional(slots[0]));
            EXPECT_TRUE(ledger.isConsistent());
        }

        /// **A piece wanted drains a chunk where no slab drains, and of a slab and a chunk the one of the fewer
        /// bytes**: an 8 MiB chunk of two slabs of 256 KiB slots and two chunks of a medium class, eight 1 MiB slots
        /// each, the first holding three. With both slabs full no slab fits elsewhere, and the second medium chunk's
        /// two, 2 MiB against the first's 3, drain into the first's five free slots: the chunk it leaves is a small
        /// class's room. With the slabs at nine and seven of sixteen, the slab of seven fits the other's seven free,
        /// 1.75 MiB: under the chunk's 2 MiB the slab drains, and over a chunk of one, 1 MiB, the chunk. Searched
        /// among the small slabs alone, the first want found nothing to drain beside two chunks half empty.
        TEST(RtxSlotLedgerTest, aPieceWantedDrainsAChunkWhereNoSlabDrainsAndTheFewerBytesOfTheTwo)
        {
            struct Case
            {
                bool mSlabsOpen;
                std::uint32_t mInSecond;
                bool mChunkDrains;
            };
            constexpr std::array<Case, 3> cases{ {
                { .mSlabsOpen = false, .mInSecond = 2, .mChunkDrains = true },
                { .mSlabsOpen = true, .mInSecond = 2, .mChunkDrains = false },
                { .mSlabsOpen = true, .mInSecond = 1, .mChunkDrains = true },
            } };
            for (std::size_t at = 0; at < cases.size(); ++at)
            {
                SCOPED_TRACE(at);
                SlotLayout layout = twoArenas();
                layout.mChunkBytes = 8 * sMiB;
                layout.mMediumStrideBytesMost = sMiB;
                SlotLedger ledger(layout);
                const ClassIndex small = ledger.classOf(SlotKind::Image, 256 * sKiB, 1);
                const ClassIndex other = ledger.classOf(SlotKind::Image, 128 * sKiB, 1);
                const ClassIndex medium = ledger.classOf(SlotKind::Image, sMiB, 1);
                chunkOf(ledger, sImages);
                std::vector<Slot> slabs;
                slabs.reserve(32);
                for (std::uint32_t slot = 0; slot < 32; ++slot)
                    slabs.push_back(ledger.reserve(small, SlotOwner{ slot }));
                const BlockIndex first = chunkOf(ledger, sImages);
                std::vector<Slot> eight;
                eight.reserve(8);
                for (std::uint32_t slot = 0; slot < 8; ++slot)
                    eight.push_back(ledger.reserve(medium, SlotOwner{ 100 + slot }));
                const BlockIndex second = chunkOf(ledger, sImages);
                std::vector<Slot> inSecond;
                inSecond.reserve(cases[at].mInSecond);
                for (std::uint32_t slot = 0; slot < cases[at].mInSecond; ++slot)
                    inSecond.push_back(ledger.reserve(medium, SlotOwner{ 200 + slot }));
                for (const std::vector<Slot>* const held : { &slabs, &eight, &inSecond })
                    for (const Slot slot : *held)
                        ledger.commit(slot);
                ASSERT_EQ(ledger.getBlockOf(eight[0]), first);
                ASSERT_EQ(ledger.getBlockOf(inSecond[0]), second);
                const auto free = [&](const Slot slot) {
                    ledger.leave(slot);
                    ledger.retire(slot, epoch(1));
                };
                for (std::size_t slot = 3; slot < 8; ++slot)
                    free(eight[slot]);
                if (cases[at].mSlabsOpen)
                {
                    for (std::size_t slot = 9; slot < 16; ++slot)
                        free(slabs[slot]);
                    for (std::size_t slot = 23; slot < 32; ++slot)
                        free(slabs[slot]);
                }
                ledger.collect(epoch(1));
                ASSERT_FALSE(ledger.hasRoom(other));

                ASSERT_EQ(ledger.drainFor(sImages, SlabTier::Small, OwnerSet{}), DrainAnswer::Started);
                EXPECT_EQ(ledger.count().mSlabsDraining, 1u);
                EXPECT_EQ(ledger.nextToMove(), std::optional(cases[at].mChunkDrains ? inSecond[0] : slabs[16]));
                while (const std::optional<Slot> moving = ledger.nextToMove())
                {
                    const Slot to = ledger.reserve(ledger.getClassOf(*moving), ledger.getOwnerOf(*moving));
                    EXPECT_EQ(ledger.getBlockOf(to), cases[at].mChunkDrains ? first : ledger.getBlockOf(slabs[0]));
                    ledger.commit(to);
                    ledger.leave(*moving);
                    ledger.retire(*moving, epoch(2));
                }
                ledger.collect(epoch(2));
                EXPECT_TRUE(ledger.hasRoom(other)) << "what drained left no room";
                EXPECT_TRUE(ledger.isConsistent());
            }
        }

        /// **A chunk wanted packs the small slabs where that empties one, and no slab where it cannot**: three 16 MiB
        /// chunks of four slabs. The first holds two slabs of 256 KiB slots at eight of sixteen each and two full
        /// slabs of 512 KiB slots; the second two slabs of 128 KiB slots at sixteen of thirty-two each and two more
        /// full of 512 KiB slots; the third one slot of a class and one of another, two pieces free. No chunk empties
        /// in a step: the first and the second each want three pieces beside two free, the third two beside none.
        /// Packed, the eight classes' slabs are eight, in three chunks of four: one chunk comes of it. So a slab
        /// drains, eight slots, 2 MiB; while its piece comes, the next is pending; and with three pieces free the
        /// second chunk's content fits them, and drains. **With a ninth slab that cannot pack, nothing is moved**: the
        /// pieces freed would empty no chunk.
        TEST(RtxSlotLedgerTest, aChunkWantedPacksTheSmallSlabsWhereThatEmptiesOne)
        {
            SlotLayout layout = twoArenas();
            layout.mChunkBytes = 16 * sMiB;
            layout.mMediumStrideBytesMost = 2 * sMiB;
            const auto fill = [](SlotLedger& ledger, const ClassIndex of, const std::uint32_t count) {
                std::vector<Slot> slots;
                slots.reserve(count);
                for (std::uint32_t at = 0; at < count; ++at)
                {
                    slots.push_back(ledger.reserve(of, SlotOwner{ at }));
                    ledger.commit(slots.back());
                }
                return slots;
            };
            const auto free
                = [](SlotLedger& ledger, const std::vector<Slot>& slots, const std::size_t from, const std::size_t to) {
                      for (std::size_t at = from; at < to; ++at)
                      {
                          ledger.leave(slots[at]);
                          ledger.retire(slots[at], epoch(1));
                      }
                  };
            for (const bool ninth : { false, true })
            {
                SCOPED_TRACE(ninth ? "a ninth slab" : "eight slabs");
                SlotLedger ledger(layout);
                const ClassIndex quarter = ledger.classOf(SlotKind::Image, 256 * sKiB, 1);
                const ClassIndex eighth = ledger.classOf(SlotKind::Image, 128 * sKiB, 1);
                const ClassIndex half = ledger.classOf(SlotKind::Image, 512 * sKiB, 1);
                const ClassIndex medium = ledger.classOf(SlotKind::Image, 2 * sMiB, 1);
                chunkOf(ledger, sImages);
                const std::vector<Slot> quarters = fill(ledger, quarter, 32);
                fill(ledger, half, 16);
                const BlockIndex second = chunkOf(ledger, sImages);
                const std::vector<Slot> eighths = fill(ledger, eighth, 64);
                fill(ledger, half, 16);
                chunkOf(ledger, sImages);
                fill(ledger, ledger.classOf(SlotKind::Image, 64 * sKiB, 1), 1);
                fill(ledger, ledger.classOf(SlotKind::Image, 32 * sKiB, 1), 1);
                if (ninth)
                    fill(ledger, ledger.classOf(SlotKind::Image, 16 * sKiB, 1), 1);
                free(ledger, quarters, 8, 16);
                free(ledger, quarters, 24, 32);
                free(ledger, eighths, 16, 32);
                free(ledger, eighths, 48, 64);
                ledger.collect(epoch(1));
                ASSERT_EQ(ledger.count().mSlabsInClass, ninth ? 11u : 10u);
                ASSERT_FALSE(ledger.hasRoom(medium));

                if (ninth)
                {
                    EXPECT_EQ(ledger.drainFor(sImages, SlabTier::Medium, OwnerSet{}), DrainAnswer::None);
                    EXPECT_EQ(ledger.count().mSlabsDraining, 0u);
                    continue;
                }
                ASSERT_EQ(ledger.drainFor(sImages, SlabTier::Medium, OwnerSet{}), DrainAnswer::Started);
                EXPECT_EQ(ledger.count().mSlabsDraining, 1u);
                EXPECT_EQ(ledger.nextToMove(), std::optional(quarters[0])) << "the first slab of the fewest bytes";
                for (std::size_t at = 0; at < 8; ++at)
                {
                    const Slot to = ledger.reserve(quarter, ledger.getOwnerOf(quarters[at]));
                    EXPECT_EQ(to.mSlab, quarters[16].mSlab) << "into the class's other slab";
                    ledger.commit(to);
                    ledger.leave(quarters[at]);
                    ledger.retire(quarters[at], epoch(2));
                }
                EXPECT_EQ(ledger.drainFor(sImages, SlabTier::Medium, OwnerSet{}), DrainAnswer::Pending)
                    << "another slab marked while the first's piece comes";
                ledger.collect(epoch(2));
                EXPECT_EQ(ledger.count().mSlabsFree, 3u);

                ASSERT_EQ(ledger.drainFor(sImages, SlabTier::Medium, OwnerSet{}), DrainAnswer::Started);
                EXPECT_EQ(ledger.count().mSlabsDraining, 4u) << "the second chunk's four slabs";
                while (const std::optional<Slot> moving = ledger.nextToMove())
                {
                    ASSERT_EQ(ledger.getBlockOf(*moving), second);
                    const Slot to = ledger.reserve(ledger.getClassOf(*moving), ledger.getOwnerOf(*moving));
                    EXPECT_NE(ledger.getBlockOf(to), second);
                    ledger.commit(to);
                    ledger.leave(*moving);
                    ledger.retire(*moving, epoch(3));
                }
                ledger.collect(epoch(3));
                EXPECT_TRUE(ledger.hasRoom(medium)) << "the chunk emptied";
                EXPECT_TRUE(ledger.isConsistent());
            }
        }

        /// **Two arenas share no slab**: a chunk of the images' arena is no room for a buffer's class, and the
        /// buffers' chunk none for an image's.
        TEST(RtxSlotLedgerTest, twoArenasShareNoSlab)
        {
            SlotLedger ledger(twoArenas());
            const ClassIndex image = ledger.classOf(SlotKind::Image, 4 * sKiB, 1);
            const ClassIndex buffer = ledger.classOf(SlotKind::Buffer, 4 * sKiB, 1);
            chunkOf(ledger, sImages);
            EXPECT_TRUE(ledger.hasRoom(image));
            EXPECT_FALSE(ledger.hasRoom(buffer));
            const BlockIndex buffers = chunkOf(ledger, sBuffers);
            ASSERT_TRUE(ledger.hasRoom(buffer));
            EXPECT_EQ(ledger.getBlockOf(ledger.reserve(buffer, SlotOwner{ 1 })), buffers);
        }

        /// **Every transition asserts the state it leaves.**
        TEST(RtxSlotLedgerTest, everyTransitionAssertsTheStateItLeaves)
        {
            const auto made = [] {
                auto ledger = std::make_unique<SlotLedger>(twoArenas());
                ledger->blockArrived(ledger->askChunk(sImages));
                return ledger;
            };
            Testing::expectAssertDies(
                [&] {
                    auto ledger = made();
                    const Slot slot = ledger->reserve(ledger->classOf(SlotKind::Image, 1, 1), SlotOwner{});
                    ledger->leave(slot);
                },
                "a slot left that was not live");
            Testing::expectAssertDies(
                [&] {
                    auto ledger = made();
                    const Slot slot = ledger->reserve(ledger->classOf(SlotKind::Image, 1, 1), SlotOwner{});
                    ledger->commit(slot);
                    ledger->retire(slot, epoch(1));
                },
                "a slot retired that was not leaving");
            Testing::expectAssertDies(
                [&] {
                    auto ledger = made();
                    const Slot slot = ledger->reserve(ledger->classOf(SlotKind::Image, 1, 1), SlotOwner{});
                    ledger->commit(slot);
                    ledger->leave(slot);
                    ledger->leave(slot);
                },
                "a slot left that was not live");
            Testing::expectAssertDies(
                [&] {
                    auto ledger = made();
                    const Slot slot = ledger->reserve(ledger->classOf(SlotKind::Image, 1, 1), SlotOwner{});
                    ledger->commit(slot);
                    ledger->commit(slot);
                },
                "a slot committed that was not reserved");
            Testing::expectAssertDies(
                [&] {
                    auto ledger = made();
                    const Slot slot = ledger->reserve(ledger->classOf(SlotKind::Image, 1, 1), SlotOwner{});
                    ledger->commit(slot);
                    ledger->unreserve(slot);
                },
                "a slot withdrawn that was not reserved");
            Testing::expectAssertDies(
                [&] {
                    auto ledger = made();
                    const ClassIndex of = ledger->classOf(SlotKind::Image, 1, 1);
                    const Slot one = ledger->reserve(of, SlotOwner{});
                    const Slot two = ledger->reserve(of, SlotOwner{});
                    ledger->commit(one);
                    ledger->commit(two);
                    ledger->leave(one);
                    ledger->leave(two);
                    ledger->retire(one, epoch(3));
                    ledger->retire(two, epoch(2));
                },
                "a slot retired at an epoch before one retired already");
            Testing::expectAssertDies(
                [&] {
                    auto ledger = made();
                    std::ignore = ledger->reserve(ledger->classOf(SlotKind::Buffer, 1, 1), SlotOwner{});
                },
                "a slot reserved in a class with no room");
            Testing::expectAssertDies(
                [&] {
                    auto ledger = made();
                    const BlockIndex chunk = *ledger->freeChunk(sImages);
                    ledger->blockArrived(chunk);
                },
                "a block arrived that was not asked for");
            Testing::expectAssertDies(
                [&] {
                    auto ledger = made();
                    const BlockIndex chunk = *ledger->freeChunk(sImages);
                    std::ignore = ledger->reserve(ledger->classOf(SlotKind::Image, 1, 1), SlotOwner{});
                    ledger->blockReleased(chunk);
                },
                "a chunk released with a slab in it");
            Testing::expectAssertDies(
                [&] {
                    SlotLayout broken = twoArenas();
                    broken.mSlabBytes = 3 * sMiB;
                    SlotLedger ledger(broken);
                },
                "a slab of no power of two");
        }
    }
}
