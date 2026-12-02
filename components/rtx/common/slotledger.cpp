#include "slotledger.hpp"

#include <algorithm>
#include <bit>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <utility>

namespace Rtx
{
    namespace
    {
        constexpr std::uint64_t roundUp(const std::uint64_t value, const std::uint64_t to)
        {
            return (value + to - 1) / to * to;
        }

        constexpr std::uint64_t ceilDiv(const std::uint64_t value, const std::uint64_t by)
        {
            return (value + by - 1) / by;
        }

        /// What a drain would empty, and the live bytes it would move.
        template <class Index>
        struct DrainCandidate
        {
            Index mRow{};
            std::uint64_t mBytes = 0;
        };

        /// A run of `pieces` among the runs counted by length, a power of two each: its order.
        constexpr std::size_t orderOf(const std::uint32_t pieces)
        {
            return static_cast<std::size_t>(std::countr_zero(pieces));
        }

        /// Whether one of the free runs counted in `free` holds a run of `pieces`.
        bool holdsRun(const std::span<const std::uint32_t> free, const std::uint32_t pieces)
        {
            return std::ranges::any_of(
                free.subspan(orderOf(pieces)), [](const std::uint32_t runs) { return runs > 0; });
        }
    }

    SlotLedger::SlotLedger(const SlotLayout& layout)
        : mLayout(layout)
    {
        assert(std::has_single_bit(layout.mChunkBytes) && "a chunk of no power of two");
        assert(std::has_single_bit(layout.mPieceBytes) && "a piece of no power of two");
        assert(layout.mPieceBytes <= layout.mChunkBytes && "a piece past its chunk");
        assert(layout.mChunkBytes / layout.mPieceBytes < sWhole && "more pieces to a chunk than a place names");
        assert(orderOf(layout.piecesPerChunk()) < sRunOrderCount && "more lengths of run than are counted");
        assert(layout.mSlotsLeast >= 2 && "a slab of one slot, which is a block of its own");
        assert(std::has_single_bit(layout.mLadderStepCount) && "a ladder of no power of two steps");
        assert(std::has_single_bit(layout.mUnitBytes) && "a unit of no power of two");
        assert(layout.mPieceBytes / layout.mUnitBytes <= 0x10000 && "more slots to a slab than a slot names");
        mDrainSlabs.reserve(layout.piecesPerChunk());
    }

    std::uint64_t SlotLedger::strideFor(
        const SlotLayout& layout, const std::uint64_t bytes, const std::uint64_t alignment)
    {
        assert(std::has_single_bit(alignment) && "an alignment of no power of two");
        // **Eight steps an octave**: past the ladder's first octave a size rounds up to a multiple of an eighth of its
        // power of two, `2^k·(8+i)/8`, at most 11% over and about 6% on average. Below it, a unit each.
        std::uint64_t units = std::max<std::uint64_t>(1, ceilDiv(bytes, layout.mUnitBytes));
        const auto octave = static_cast<std::uint32_t>(std::bit_width(units)) - 1;
        const auto stepsLog = static_cast<std::uint32_t>(std::countr_zero(layout.mLadderStepCount));
        if (octave > stepsLog)
            units = roundUp(units, std::uint64_t{ 1 } << (octave - stepsLog));
        return roundUp(units * layout.mUnitBytes, std::max<std::uint64_t>(alignment, layout.mUnitBytes));
    }

    ClassIndex SlotLedger::classOf(const SlotKind kind, const std::uint64_t bytes, const std::uint64_t alignment)
    {
        const std::uint64_t stride = strideFor(mLayout, bytes, alignment);
        for (std::uint32_t at = 0; at < mClasses.size(); ++at)
        {
            const SizeClass& held = mClasses[ClassIndex(at)];
            if (held.mKind == kind && held.mStride == stride)
                return ClassIndex(at);
        }

        SizeClass made;
        made.mKind = kind;
        made.mArena = mLayout.mArenaOf[static_cast<std::size_t>(kind)];
        made.mStride = stride;
        made.mSlabPieces = mLayout.slabPiecesFor(stride);
        made.mSlotsPerSlab = made.mSlabPieces == 0
            ? 1
            : static_cast<std::uint32_t>(std::uint64_t{ made.mSlabPieces } * mLayout.mPieceBytes / stride);
        mClasses.push_back(std::move(made));
        mDrainNeed.push_back(0);
        return ClassIndex(static_cast<std::uint32_t>(mClasses.size() - 1));
    }

    std::uint64_t SlotLedger::getStrideBytes(const ClassIndex of) const
    {
        return mClasses[of].mStride;
    }

    ArenaIndex SlotLedger::getArena(const ClassIndex of) const
    {
        return mClasses[of].mArena;
    }

    bool SlotLedger::isLarge(const ClassIndex of) const
    {
        return mClasses[of].mSlabPieces == 0;
    }

    std::uint32_t SlotLedger::getSlabPieces(const ClassIndex of) const
    {
        return mClasses[of].mSlabPieces;
    }

    std::uint32_t SlotLedger::getSlotsPerSlab(const ClassIndex of) const
    {
        return mClasses[of].mSlotsPerSlab;
    }

    BlockIndex SlotLedger::takeBlockRow()
    {
        if (const BlockIndex free = mFreeBlockRows.take(); !free.isNone())
            return free;
        mBlocks.push_back(Block{});
        return BlockIndex(static_cast<std::uint32_t>(mBlocks.size() - 1));
    }

    BlockIndex SlotLedger::askChunk(const ArenaIndex arena)
    {
        const BlockIndex row = takeBlockRow();
        Block& block = mBlocks[row];
        block = Block{};
        block.mState = BlockState::Asked;
        block.mUse = BlockUse::Chunk;
        block.mArena = arena;
        block.mBytes = mLayout.mChunkBytes;
        block.mPieces.assign(piecesPerChunk(), SlabIndex(sNoRow));
        ++mCounts.mBlocksAsked;
        return row;
    }

    BlockIndex SlotLedger::askLarge(const ClassIndex of)
    {
        assert(isLarge(of) && "a block of its own asked for a class that shares slabs");
        const BlockIndex row = takeBlockRow();
        Block& block = mBlocks[row];
        block = Block{};
        block.mState = BlockState::Asked;
        block.mUse = BlockUse::Large;
        block.mArena = mClasses[of].mArena;
        block.mBytes = mClasses[of].mStride;
        block.mLargeClass = of;
        ++mCounts.mBlocksAsked;
        return row;
    }

    void SlotLedger::blockArrived(const BlockIndex block)
    {
        Block& held = mBlocks[block];
        assert(held.mState == BlockState::Asked && "a block arrived that was not asked for");
        held.mState = BlockState::Held;
        --mCounts.mBlocksAsked;
        ++mCounts.mBlocksHeld;
        mCounts.mBytesHeld += held.mBytes;
        if (held.mUse == BlockUse::Large)
            mClasses[held.mLargeClass].mArrived.push_back(block);
        else
            mCounts.mPiecesFree += piecesPerChunk();
    }

    void SlotLedger::blockRefused(const BlockIndex block)
    {
        Block& refused = mBlocks[block];
        assert(refused.mState == BlockState::Asked && "a block refused that was not asked for");
        refused = Block{};
        --mCounts.mBlocksAsked;
        mFreeBlockRows.free(block);
    }

    bool SlotLedger::isChunkOf(const Block& block, const ArenaIndex arena) const
    {
        return block.mArena == arena && block.mState == BlockState::Held && block.mUse == BlockUse::Chunk;
    }

    bool SlotLedger::isFreeChunk(const Block& block) const
    {
        return block.mState == BlockState::Held && block.mUse == BlockUse::Chunk
            && std::ranges::all_of(block.mPieces, [](const SlabIndex piece) { return piece.isNone(); });
    }

    std::optional<BlockIndex> SlotLedger::freeChunk(const ArenaIndex arena) const
    {
        for (std::uint32_t at = 0; at < mBlocks.size(); ++at)
        {
            const Block& block = mBlocks[BlockIndex(at)];
            if (block.mArena == arena && isFreeChunk(block))
                return BlockIndex(at);
        }
        return std::nullopt;
    }

    std::optional<BlockIndex> SlotLedger::freeLargeBlock(const ClassIndex of) const
    {
        const SizeClass& held = mClasses[of];
        return held.mArrived.empty() ? std::nullopt : std::optional(held.mArrived.front());
    }

    void SlotLedger::blockReleased(const BlockIndex block)
    {
        Block& released = mBlocks[block];
        assert(released.mState == BlockState::Held && "a block released that is not held");
        assert(released.mWhole.isNone() && "a block released with a slab in it");
        assert(std::ranges::all_of(released.mPieces, [](const SlabIndex piece) { return piece.isNone(); })
            && "a chunk released with a slab in it");
        if (released.mUse == BlockUse::Large)
            std::erase(mClasses[released.mLargeClass].mArrived, block);
        else
            mCounts.mPiecesFree -= piecesPerChunk();
        --mCounts.mBlocksHeld;
        mCounts.mBytesHeld -= released.mBytes;
        released = Block{};
        mFreeBlockRows.free(block);
    }

    std::uint64_t SlotLedger::getBlockBytes(const BlockIndex block) const
    {
        return mBlocks[block].mBytes;
    }

    std::uint32_t SlotLedger::getChunkCount(const ArenaIndex arena) const
    {
        return static_cast<std::uint32_t>(std::ranges::count_if(mBlocks, [&](const Block& block) {
            return block.mArena == arena && block.mUse == BlockUse::Chunk && block.mState != BlockState::Gone;
        }));
    }

    bool SlotLedger::isChunkAsked(const ArenaIndex arena) const
    {
        return std::ranges::any_of(mBlocks, [&](const Block& block) {
            return block.mArena == arena && block.mUse == BlockUse::Chunk && block.mState == BlockState::Asked;
        });
    }

    std::uint32_t SlotLedger::getLargeBlockCount(const ClassIndex of) const
    {
        return static_cast<std::uint32_t>(std::ranges::count_if(mBlocks, [&](const Block& block) {
            return block.mUse == BlockUse::Large && block.mLargeClass == of && block.mState != BlockState::Gone;
        }));
    }

    bool SlotLedger::isFreeRun(const Run run, const FreeAs as) const
    {
        assert(std::has_single_bit(run.mPieces) && "a run of no power of two pieces");
        assert(run.mPiece % run.mPieces == 0 && "a run off its own length's multiple");
        assert(run.end() <= piecesPerChunk() && "a run past its chunk");
        if (as == FreeAs::Now
            && std::ranges::any_of(mEmptying, [&](const Run& emptying) { return emptying.overlaps(run); }))
            return false;
        const Block& block = mBlocks[run.mBlock];
        for (std::uint32_t piece = run.mPiece; piece < run.end(); ++piece)
        {
            const SlabIndex row = block.mPieces[piece];
            if (!row.isNone() && (as == FreeAs::Now || mSlabs[row].mState != SlabState::Draining))
                return false;
        }
        return true;
    }

    template <class Visit>
    void SlotLedger::forEachFreeRun(const Run run, const FreeAs as, const Visit& visit) const
    {
        if (isFreeRun(run, as))
        {
            visit(run);
            return;
        }
        if (run.mPieces == 1)
            return;
        // A buddy's halves, down to a piece: no deeper than a chunk has lengths of run.
        const std::uint32_t half = run.mPieces / 2;
        forEachFreeRun(Run{ .mBlock = run.mBlock, .mPiece = run.mPiece, .mPieces = half }, as, visit);
        forEachFreeRun(Run{ .mBlock = run.mBlock, .mPiece = run.mPiece + half, .mPieces = half }, as, visit);
    }

    SlotLedger::RunCounts SlotLedger::countFreeRuns(const Run run, const FreeAs as) const
    {
        RunCounts counts{};
        forEachFreeRun(run, as, [&](const Run& free) { ++counts[orderOf(free.mPieces)]; });
        return counts;
    }

    SlotLedger::RunCounts SlotLedger::freeRunsOf(const ArenaIndex arena, const FreeAs as) const
    {
        RunCounts counts{};
        for (std::uint32_t at = 0; at < mBlocks.size(); ++at)
            if (isChunkOf(mBlocks[BlockIndex(at)], arena))
                forEachFreeRun(Run{ .mBlock = BlockIndex(at), .mPiece = 0, .mPieces = piecesPerChunk() }, as,
                    [&](const Run& free) { ++counts[orderOf(free.mPieces)]; });
        return counts;
    }

    std::optional<SlotLedger::Run> SlotLedger::findFreeRun(const ArenaIndex arena, const std::uint32_t pieces) const
    {
        assert(std::has_single_bit(pieces) && "a run of no power of two pieces");
        assert(pieces <= piecesPerChunk() && "a run longer than a chunk");
        std::optional<Run> best;
        std::uint32_t bestWithin = 0;
        std::uint32_t bestUsed = 0;
        for (std::uint32_t at = 0; at < mBlocks.size(); ++at)
        {
            const Block& block = mBlocks[BlockIndex(at)];
            if (!isChunkOf(block, arena))
                continue;
            const auto used = static_cast<std::uint32_t>(
                std::ranges::count_if(block.mPieces, [](const SlabIndex piece) { return !piece.isNone(); }));
            if (piecesPerChunk() - used < pieces)
                continue;
            forEachFreeRun(Run{ .mBlock = BlockIndex(at), .mPiece = 0, .mPieces = piecesPerChunk() }, FreeAs::Now,
                [&](const Run& within) {
                    if (within.mPieces < pieces)
                        return;
                    if (best.has_value()
                        && (within.mPieces > bestWithin || (within.mPieces == bestWithin && used <= bestUsed)))
                        return;
                    best = Run{ .mBlock = within.mBlock, .mPiece = within.mPiece, .mPieces = pieces };
                    bestWithin = within.mPieces;
                    bestUsed = used;
                });
        }
        return best;
    }

    bool SlotLedger::hasRoom(const ClassIndex of) const
    {
        const SizeClass& held = mClasses[of];
        if (!held.mOpen.empty())
            return true;
        if (held.mSlabPieces == 0)
            return !held.mArrived.empty();
        return findFreeRun(held.mArena, held.mSlabPieces).has_value();
    }

    SlabIndex SlotLedger::openSlab(const ClassIndex of, const BlockIndex block, const std::uint8_t piece)
    {
        SlabIndex row = mFreeSlabRows.take();
        if (row.isNone())
        {
            mSlabs.push_back(Slab{});
            row = SlabIndex(static_cast<std::uint32_t>(mSlabs.size() - 1));
        }

        const SizeClass& held = mClasses[of];
        Slab& slab = mSlabs[row];
        assert(slab.mState == SlabState::Unused && "a slab opened over one in use");
        slab.mState = SlabState::InClass;
        slab.mBlock = block;
        slab.mPiece = piece;
        slab.mClass = of;
        slab.mSlots.assign(held.mSlotsPerSlab, SlotState::Free);
        assert(slab.mLive == 0 && "a slab row given back with a live slot counted");
        assert(slab.mReserved == 0 && "a slab row given back with a reserved slot counted");
        slab.mOwners.assign(held.mSlotsPerSlab, SlotOwner{});
        slab.mFree.clear();
        // Descending, so the lowest slot is taken first.
        for (std::uint32_t at = held.mSlotsPerSlab; at > 0; --at)
            slab.mFree.push_back(static_cast<std::uint16_t>(at - 1));
        ++mCounts.mSlabsInClass;
        mCounts.mSlotsFree += held.mSlotsPerSlab;

        Block& in = mBlocks[block];
        if (piece == sWhole)
        {
            in.mWhole = row;
            std::erase(mClasses[of].mArrived, block);
        }
        else
        {
            for (std::uint32_t at = 0; at < held.mSlabPieces; ++at)
            {
                assert(in.mPieces[piece + at].isNone() && "a slab opened over a piece in use");
                in.mPieces[piece + at] = row;
            }
            mCounts.mPiecesFree -= held.mSlabPieces;
        }
        mClasses[of].mOpen.push_back(row);
        return row;
    }

    void SlotLedger::closeSlab(const SlabIndex row)
    {
        Slab& slab = mSlabs[row];
        assert(slab.mFree.size() == slab.mSlots.size() && "a slab closed with a slot held");
        SizeClass& held = mClasses[slab.mClass];
        std::erase(held.mOpen, row);
        Block& block = mBlocks[slab.mBlock];
        if (slab.mPiece == sWhole)
        {
            block.mWhole = sNoRow;
            // A block of its own emptied is its class's to take again, or the device's to have back.
            held.mArrived.push_back(slab.mBlock);
        }
        else
        {
            for (std::uint32_t at = 0; at < held.mSlabPieces; ++at)
                block.mPieces[slab.mPiece + at] = sNoRow;
            mCounts.mPiecesFree += held.mSlabPieces;
            // A run a drain empties is anyone's once no slab stands in it.
            std::erase_if(mEmptying, [&](const Run& run) {
                return run.mBlock == slab.mBlock
                    && std::ranges::all_of(std::span(block.mPieces).subspan(run.mPiece, run.mPieces),
                        [](const SlabIndex piece) { return piece.isNone(); });
            });
        }
        if (slab.mState == SlabState::Draining)
            --mCounts.mSlabsDraining;
        else
            --mCounts.mSlabsInClass;
        mCounts.mSlotsFree -= static_cast<std::uint32_t>(slab.mSlots.size());

        slab.mState = SlabState::Unused;
        slab.mBlock = sNoRow;
        slab.mClass = sNoRow;
        slab.mSlots.clear();
        slab.mOwners.clear();
        slab.mFree.clear();
        mFreeSlabRows.free(row);
    }

    Slot SlotLedger::reserve(const ClassIndex of, const SlotOwner owner)
    {
        assert(hasRoom(of) && "a slot reserved in a class with no room");
        SizeClass& held = mClasses[of];

        SlabIndex chosen = sNoRow;
        if (!held.mOpen.empty())
        {
            // The fullest, lowest first among equals, so the emptiest is left to drain.
            chosen = *std::ranges::min_element(held.mOpen, [&](const SlabIndex a, const SlabIndex b) {
                const std::size_t freeA = mSlabs[a].mFree.size();
                const std::size_t freeB = mSlabs[b].mFree.size();
                return freeA != freeB ? freeA < freeB : a < b;
            });
        }
        else if (held.mSlabPieces == 0)
            chosen = openSlab(of, held.mArrived.front(), sWhole);
        else
        {
            const Run run = *findFreeRun(held.mArena, held.mSlabPieces);
            chosen = openSlab(of, run.mBlock, static_cast<std::uint8_t>(run.mPiece));
        }

        Slab& slab = mSlabs[chosen];
        const std::uint16_t at = slab.mFree.back();
        slab.mFree.pop_back();
        assert(slab.mSlots[at] == SlotState::Free && "a free list naming a slot in use");
        slab.mSlots[at] = SlotState::Reserved;
        slab.mOwners[at] = owner;
        ++slab.mReserved;
        --mCounts.mSlotsFree;
        ++mCounts.mSlotsReserved;
        mCounts.mBytesInSlots += held.mStride;
        if (slab.mFree.empty())
            std::erase(mClasses[of].mOpen, chosen);
        return Slot{ .mSlab = chosen, .mAt = at };
    }

    SlotLedger::Slab& SlotLedger::slabOf(const Slot slot)
    {
        assert(!slot.mSlab.isNone() && "no slot");
        return mSlabs[slot.mSlab];
    }

    const SlotLedger::Slab& SlotLedger::slabOf(const Slot slot) const
    {
        assert(!slot.mSlab.isNone() && "no slot");
        return mSlabs[slot.mSlab];
    }

    void SlotLedger::commit(const Slot slot)
    {
        Slab& slab = slabOf(slot);
        assert(slab.mSlots[slot.mAt] == SlotState::Reserved && "a slot committed that was not reserved");
        slab.mSlots[slot.mAt] = SlotState::Live;
        --slab.mReserved;
        ++slab.mLive;
        --mCounts.mSlotsReserved;
        ++mCounts.mSlotsLive;
    }

    void SlotLedger::freeSlot(const Slot slot)
    {
        Slab& slab = slabOf(slot);
        slab.mSlots[slot.mAt] = SlotState::Free;
        slab.mFree.push_back(slot.mAt);
        ++mCounts.mSlotsFree;
        mCounts.mBytesInSlots -= mClasses[slab.mClass].mStride;
        if (slab.mFree.size() == slab.mSlots.size())
        {
            closeSlab(slot.mSlab);
            return;
        }
        if (slab.mState == SlabState::InClass && slab.mFree.size() == 1)
            mClasses[slab.mClass].mOpen.push_back(slot.mSlab);
    }

    void SlotLedger::unreserve(const Slot slot)
    {
        Slab& slab = slabOf(slot);
        assert(slab.mSlots[slot.mAt] == SlotState::Reserved && "a slot withdrawn that was not reserved");
        --slab.mReserved;
        --mCounts.mSlotsReserved;
        freeSlot(slot);
    }

    void SlotLedger::leave(const Slot slot)
    {
        Slab& slab = slabOf(slot);
        assert(slab.mSlots[slot.mAt] == SlotState::Live && "a slot left that was not live");
        slab.mSlots[slot.mAt] = SlotState::Leaving;
        --slab.mLive;
        --mCounts.mSlotsLive;
        ++mCounts.mSlotsRetiring;
    }

    void SlotLedger::retire(const Slot slot, const DeviceEpoch until)
    {
        Slab& slab = slabOf(slot);
        assert(slab.mSlots[slot.mAt] == SlotState::Leaving && "a slot retired that was not leaving");
        assert(until >= mLastRetired && "a slot retired at an epoch before one retired already");
        slab.mSlots[slot.mAt] = SlotState::Retiring;
        mRetiring.hold(until.mValue, slot);
        mLastRetired = until;
    }

    void SlotLedger::collect(const DeviceEpoch finished)
    {
        mRetiring.releaseThrough(finished.mValue, [&](const Slot slot) {
            assert(slabOf(slot).mSlots[slot.mAt] == SlotState::Retiring && "a slot collected that was not retiring");
            --mCounts.mSlotsRetiring;
            freeSlot(slot);
        });
    }

    BlockIndex SlotLedger::getBlockOf(const Slot slot) const
    {
        return slabOf(slot).mBlock;
    }

    std::uint64_t SlotLedger::getOffsetOf(const Slot slot) const
    {
        const Slab& slab = slabOf(slot);
        const std::uint64_t base = slab.mPiece == sWhole ? 0 : std::uint64_t{ slab.mPiece } * mLayout.mPieceBytes;
        return base + std::uint64_t{ slot.mAt } * mClasses[slab.mClass].mStride;
    }

    ClassIndex SlotLedger::getClassOf(const Slot slot) const
    {
        return slabOf(slot).mClass;
    }

    SlotOwner SlotLedger::getOwnerOf(const Slot slot) const
    {
        return slabOf(slot).mOwners[slot.mAt];
    }

    bool SlotLedger::isReserved(const Slot slot) const
    {
        return slabOf(slot).mSlots[slot.mAt] == SlotState::Reserved;
    }

    bool SlotLedger::isPinned(const Slab& slab, const OwnerSet& pinned) const
    {
        if (slab.mReserved > 0)
            return true;
        if (pinned.mValues.empty())
            return false;
        for (std::size_t slot = 0; slot < slab.mSlots.size(); ++slot)
            if (slab.mSlots[slot] == SlotState::Live && pinned.holds(slab.mOwners[slot]))
                return true;
        return false;
    }

    bool SlotLedger::fitsElsewhere(RunCounts free)
    {
        // What the slabs hold of each class together must fit that class's free slots outside them.
        mDrainClasses.clear();
        for (const SlabIndex row : mDrainSlabs)
        {
            const Slab& slab = mSlabs[row];
            if (slab.mLive == 0)
                continue;
            if (mDrainNeed[slab.mClass.at()] == 0)
                mDrainClasses.push_back(slab.mClass);
            mDrainNeed[slab.mClass.at()] += slab.mLive;
        }
        RunCounts wanted{};
        for (const ClassIndex of : mDrainClasses)
        {
            const SizeClass& held = mClasses[of];
            const std::uint32_t need = std::exchange(mDrainNeed[of.at()], 0);
            std::uint32_t outside = 0;
            for (const SlabIndex open : held.mOpen)
                if (std::ranges::find(mDrainSlabs, open) == mDrainSlabs.end())
                    outside += static_cast<std::uint32_t>(mSlabs[open].mFree.size());
            if (need > outside)
                wanted[orderOf(held.mSlabPieces)]
                    += static_cast<std::uint32_t>(ceilDiv(need - outside, held.mSlotsPerSlab));
        }

        // **And what does not, new slabs of its class**: the longest first, each in the shortest free run that holds
        // it, whose other halves stay free.
        for (std::size_t order = wanted.size(); order-- > 0;)
            for (std::uint32_t slab = wanted[order]; slab > 0; --slab)
            {
                std::size_t from = order;
                while (from < free.size() && free[from] == 0)
                    ++from;
                if (from == free.size())
                    return false;
                --free[from];
                for (std::size_t left = order; left < from; ++left)
                    ++free[left];
            }
        return true;
    }

    bool SlotLedger::packingFrees(const ArenaIndex arena, const std::uint32_t pieces, const OwnerSet& pinned)
    {
        const std::uint32_t perChunk = piecesPerChunk();
        std::uint32_t held = 0;
        std::uint32_t packed = 0;
        bool oneMoves = false;
        mDrainClasses.clear();
        for (const Block& block : mBlocks)
        {
            if (!isChunkOf(block, arena))
                continue;
            held += perChunk;
            for (std::uint32_t from = 0; from < perChunk; from += pieces)
            {
                bool moves = true;
                for (std::uint32_t piece = from; piece < from + pieces; ++piece)
                {
                    const SlabIndex row = block.mPieces[piece];
                    if (row.isNone())
                        continue;
                    const Slab& slab = mSlabs[row];
                    // A slab that drains has moved what it held: `drainFor` answers pending while one still moves.
                    if (slab.mState != SlabState::InClass)
                        continue;
                    const bool fixed = isPinned(slab, pinned);
                    moves = moves && !fixed;
                    // Counted at the first piece of its run, which a run longer than this one begins before.
                    if (slab.mPiece != piece)
                        continue;
                    if (fixed)
                    {
                        packed += mClasses[slab.mClass].mSlabPieces;
                        continue;
                    }
                    if (slab.mLive == 0)
                        continue;
                    if (mDrainNeed[slab.mClass.at()] == 0)
                        mDrainClasses.push_back(slab.mClass);
                    mDrainNeed[slab.mClass.at()] += slab.mLive;
                }
                oneMoves = oneMoves || moves;
            }
        }
        for (const ClassIndex of : mDrainClasses)
            packed += static_cast<std::uint32_t>(
                ceilDiv(std::exchange(mDrainNeed[of.at()], 0), mClasses[of].mSlotsPerSlab) * mClasses[of].mSlabPieces);
        return oneMoves && packed + pieces <= held;
    }

    DrainAnswer SlotLedger::drainFor(const ArenaIndex arena, const std::uint32_t pieces, const OwnerSet& pinned)
    {
        assert(std::has_single_bit(pieces) && "a run of no power of two pieces");
        assert(pieces <= piecesPerChunk() && "a run longer than a chunk");
        const RunCounts free = freeRunsOf(arena, FreeAs::Now);
        if (holdsRun(free, pieces))
            return DrainAnswer::None;

        // **One drains already**: while a slab still moves nothing is started beside it, whose need would be weighed
        // against the free slots the first is on its way to. A slab whose live slots all moved names nothing to move
        // until a collect frees it, and each hand-over between marked another beside it: where the pieces it leaves
        // make the run wanted, that run is on its way.
        bool moving = false;
        bool drained = false;
        for (const Slab& slab : mSlabs)
        {
            if (slab.mState != SlabState::Draining || mClasses[slab.mClass].mArena != arena)
                continue;
            moving = moving || slab.mLive > 0;
            drained = true;
        }
        if (moving || (drained && holdsRun(freeRunsOf(arena, FreeAs::OnceDrained), pieces)))
            return DrainAnswer::Pending;

        const auto mark = [&](const SlabIndex row) {
            Slab& slab = mSlabs[row];
            assert(slab.mState == SlabState::InClass && "a slab marked draining that was not in its class");
            slab.mState = SlabState::Draining;
            --mCounts.mSlabsInClass;
            ++mCounts.mSlabsDraining;
            std::erase(mClasses[slab.mClass].mOpen, row);
        };

        // **Every aligned run of the length wanted, by the slabs that stand in it**: a slab longer than the run is the
        // whole of what empties, and a run of several slabs empties them together. A run with no slab in it is one
        // another drain empties.
        std::optional<DrainCandidate<Run>> best;
        for (std::uint32_t at = 0; at < mBlocks.size(); ++at)
        {
            const Block& block = mBlocks[BlockIndex(at)];
            if (!isChunkOf(block, arena))
                continue;
            for (std::uint32_t from = 0; from < piecesPerChunk(); from += pieces)
            {
                const Run run{ .mBlock = BlockIndex(at), .mPiece = from, .mPieces = pieces };
                mDrainSlabs.clear();
                std::uint64_t bytes = 0;
                bool may = true;
                for (std::uint32_t piece = run.mPiece; piece < run.end(); ++piece)
                {
                    const SlabIndex row = block.mPieces[piece];
                    if (row.isNone() || (!mDrainSlabs.empty() && mDrainSlabs.back() == row))
                        continue;
                    const Slab& slab = mSlabs[row];
                    // A slab that begins before the run holds the whole of it, and was weighed at the run it begins.
                    may = may && slab.mPiece >= run.mPiece && slab.mState == SlabState::InClass
                        && !isPinned(slab, pinned);
                    bytes += std::uint64_t{ slab.mLive } * mClasses[slab.mClass].mStride;
                    mDrainSlabs.push_back(row);
                }
                if (mDrainSlabs.empty() || !may || (best.has_value() && bytes >= best->mBytes))
                    continue;
                // The free runs inside the run are no room for what leaves it.
                const RunCounts inside = countFreeRuns(run, FreeAs::Now);
                RunCounts outside = free;
                for (std::size_t order = 0; order < outside.size(); ++order)
                    outside[order] -= inside[order];
                if (fitsElsewhere(outside))
                    best = DrainCandidate<Run>{ .mRow = run, .mBytes = bytes };
            }
        }
        if (best.has_value())
        {
            const Block& block = mBlocks[best->mRow.mBlock];
            for (std::uint32_t piece = best->mRow.mPiece; piece < best->mRow.end(); ++piece)
                if (const SlabIndex row = block.mPieces[piece];
                    !row.isNone() && mSlabs[row].mState == SlabState::InClass)
                    mark(row);
            mEmptying.push_back(best->mRow);
            return DrainAnswer::Started;
        }

        // **No run empties yet: a slab its class has to spare**, the fewest bytes, whose pieces are what the next
        // weighing fits a run into, only where the slabs packed leave one.
        std::optional<DrainCandidate<SlabIndex>> spare;
        for (std::uint32_t at = 0; at < mSlabs.size(); ++at)
        {
            const Slab& slab = mSlabs[SlabIndex(at)];
            if (slab.mState != SlabState::InClass || slab.mPiece == sWhole)
                continue;
            const SizeClass& held = mClasses[slab.mClass];
            if (held.mArena != arena || isPinned(slab, pinned))
                continue;
            std::uint32_t outside = 0;
            for (const SlabIndex open : held.mOpen)
                if (open != SlabIndex(at))
                    outside += static_cast<std::uint32_t>(mSlabs[open].mFree.size());
            if (slab.mLive > outside)
                continue;
            const std::uint64_t bytes = std::uint64_t{ slab.mLive } * held.mStride;
            if (!spare.has_value() || bytes < spare->mBytes)
                spare = DrainCandidate<SlabIndex>{ .mRow = SlabIndex(at), .mBytes = bytes };
        }
        if (!spare.has_value() || !packingFrees(arena, pieces, pinned))
            return DrainAnswer::None;
        // Pieces on their way are what the run wanted waits for: the next weighing counts them free.
        if (drained)
            return DrainAnswer::Pending;
        mark(spare->mRow);
        return DrainAnswer::Started;
    }

    std::optional<Slot> SlotLedger::nextToMove() const
    {
        for (std::uint32_t at = 0; at < mSlabs.size(); ++at)
        {
            const Slab& slab = mSlabs[SlabIndex(at)];
            if (slab.mState != SlabState::Draining)
                continue;
            for (std::size_t slot = 0; slot < slab.mSlots.size(); ++slot)
                if (slab.mSlots[slot] == SlotState::Live)
                    return Slot{ .mSlab = SlabIndex(at), .mAt = static_cast<std::uint16_t>(slot) };
        }
        return std::nullopt;
    }

    std::optional<Slot> SlotLedger::nextToMove(const OwnerSet& of) const
    {
        for (std::uint32_t at = 0; at < mSlabs.size(); ++at)
        {
            const Slab& slab = mSlabs[SlabIndex(at)];
            if (slab.mState != SlabState::Draining)
                continue;
            for (std::size_t slot = 0; slot < slab.mSlots.size(); ++slot)
                if (slab.mSlots[slot] == SlotState::Live && of.holds(slab.mOwners[slot]))
                    return Slot{ .mSlab = SlabIndex(at), .mAt = static_cast<std::uint16_t>(slot) };
        }
        return std::nullopt;
    }

    void SlotLedger::abandonDrain(const Slot slot)
    {
        const Slab& named = slabOf(slot);
        assert(named.mState == SlabState::Draining && "a drain abandoned that was not draining");
        assert(named.mPiece != sWhole && "a drain of a block of its own");
        const auto giveBack = [&](const SlabIndex row) {
            Slab& slab = mSlabs[row];
            if (slab.mState != SlabState::Draining)
                return;
            slab.mState = SlabState::InClass;
            --mCounts.mSlabsDraining;
            ++mCounts.mSlabsInClass;
            if (!slab.mFree.empty())
                mClasses[slab.mClass].mOpen.push_back(row);
        };
        const Run stands{
            .mBlock = named.mBlock, .mPiece = named.mPiece, .mPieces = mClasses[named.mClass].mSlabPieces
        };
        const auto emptying = std::ranges::find_if(mEmptying, [&](const Run& run) { return run.overlaps(stands); });
        if (emptying == mEmptying.end())
        {
            giveBack(slot.mSlab);
            return;
        }
        // **The run it was emptied for is given up whole**: with one slab of it back in its class the run never
        // empties, and the others moved their slots out for pieces no run came of.
        for (const SlabIndex row :
            std::span(mBlocks[emptying->mBlock].mPieces).subspan(emptying->mPiece, emptying->mPieces))
            if (!row.isNone())
                giveBack(row);
        mEmptying.erase(emptying);
    }

    SlotCounts SlotLedger::recount() const
    {
        SlotCounts counts;
        for (const Block& block : mBlocks)
        {
            counts.mBlocksAsked += block.mState == BlockState::Asked ? 1 : 0;
            if (block.mState == BlockState::Held)
            {
                ++counts.mBlocksHeld;
                counts.mBytesHeld += block.mBytes;
                if (block.mUse == BlockUse::Chunk)
                    counts.mPiecesFree += static_cast<std::uint32_t>(
                        std::ranges::count_if(block.mPieces, [](const SlabIndex piece) { return piece.isNone(); }));
            }
        }
        for (const Slab& slab : mSlabs)
        {
            if (slab.mState == SlabState::Unused)
                continue;
            counts.mSlabsInClass += slab.mState == SlabState::InClass ? 1 : 0;
            counts.mSlabsDraining += slab.mState == SlabState::Draining ? 1 : 0;
            for (const SlotState state : slab.mSlots)
            {
                counts.mBytesInSlots += state == SlotState::Free ? 0 : mClasses[slab.mClass].mStride;
                counts.mSlotsFree += state == SlotState::Free ? 1 : 0;
                counts.mSlotsReserved += state == SlotState::Reserved ? 1 : 0;
                counts.mSlotsLive += state == SlotState::Live ? 1 : 0;
                counts.mSlotsRetiring += state == SlotState::Leaving || state == SlotState::Retiring ? 1 : 0;
            }
        }
        return counts;
    }

    bool SlotLedger::isConsistent() const
    {
        std::uint32_t retiring = 0;
        for (std::uint32_t at = 0; at < mSlabs.size(); ++at)
        {
            const Slab& slab = mSlabs[SlabIndex(at)];
            if (slab.mState == SlabState::Unused)
                continue;
            const SizeClass& held = mClasses[slab.mClass];
            const auto free = static_cast<std::uint32_t>(std::ranges::count(slab.mSlots, SlotState::Free));
            if (slab.mSlots.size() != held.mSlotsPerSlab || free != slab.mFree.size() || free == slab.mSlots.size())
                return false;
            if (std::cmp_not_equal(slab.mLive, std::ranges::count(slab.mSlots, SlotState::Live))
                || std::cmp_not_equal(slab.mReserved, std::ranges::count(slab.mSlots, SlotState::Reserved)))
                return false;
            for (const std::uint16_t slot : slab.mFree)
                if (slab.mSlots[slot] != SlotState::Free)
                    return false;
            const bool open = std::ranges::find(held.mOpen, SlabIndex(at)) != held.mOpen.end();
            if (open != (slab.mState == SlabState::InClass && free > 0))
                return false;
            const Block& block = mBlocks[slab.mBlock];
            if (block.mState != BlockState::Held)
                return false;
            if (slab.mPiece == sWhole)
            {
                if (block.mWhole != SlabIndex(at))
                    return false;
            }
            else
                for (std::uint32_t piece = 0; piece < held.mSlabPieces; ++piece)
                    if (block.mPieces[slab.mPiece + piece] != SlabIndex(at))
                        return false;
            retiring += static_cast<std::uint32_t>(std::ranges::count(slab.mSlots, SlotState::Retiring));
        }
        for (const Run& run : mEmptying)
        {
            const Block& block = mBlocks[run.mBlock];
            if (block.mState != BlockState::Held || block.mUse != BlockUse::Chunk || run.mPiece % run.mPieces != 0)
                return false;
            bool stands = false;
            for (std::uint32_t piece = run.mPiece; piece < run.end(); ++piece)
            {
                const SlabIndex row = block.mPieces[piece];
                if (row.isNone())
                    continue;
                if (mSlabs[row].mState != SlabState::Draining)
                    return false;
                stands = true;
            }
            if (!stands)
                return false;
        }
        return retiring == mRetiring.size() && recount() == mCounts;
    }
}
