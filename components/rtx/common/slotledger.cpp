#include "slotledger.hpp"

#include <algorithm>
#include <bit>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <optional>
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
            Index mRow = sNoRow;
            std::uint64_t mBytes = 0;
        };
    }

    SlotLedger::SlotLedger(const SlotLayout& layout)
        : mLayout(layout)
    {
        assert(std::has_single_bit(layout.mChunkBytes) && "a chunk of no power of two");
        assert(std::has_single_bit(layout.mSlabBytes) && "a slab of no power of two");
        assert(layout.mSlabBytes <= layout.mChunkBytes && "a slab past its chunk");
        assert(layout.mChunkBytes / layout.mSlabBytes <= sWhole && "more slabs to a chunk than a place names");
        assert(std::has_single_bit(layout.mLadderStepCount) && "a ladder of no power of two steps");
        assert(std::has_single_bit(layout.mUnitBytes) && "a unit of no power of two");
        assert(layout.mSmallStrideBytesMost < layout.mMediumStrideBytesMost && "the tiers do not rise");
        assert(layout.mSlabBytes / layout.mSmallStrideBytesMost >= 8 && "a small slab of fewer than eight slots");
        assert(layout.mChunkBytes / layout.mMediumStrideBytesMost >= 8 && "a medium slab of fewer than eight slots");
        assert(layout.mSlabBytes / layout.mUnitBytes <= 0x10000 && "more slots to a slab than a slot names");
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
        made.mTier = stride <= mLayout.mSmallStrideBytesMost ? SlabTier::Small
            : stride <= mLayout.mMediumStrideBytesMost       ? SlabTier::Medium
                                                             : SlabTier::Large;
        made.mSlotsPerSlab = static_cast<std::uint32_t>(slabBytesOf(made.mTier, stride) / stride);
        mClasses.push_back(std::move(made));
        mDrainNeed.push_back(0);
        return ClassIndex(static_cast<std::uint32_t>(mClasses.size() - 1));
    }

    std::uint64_t SlotLedger::slabBytesOf(const SlabTier tier, const std::uint64_t stride) const
    {
        switch (tier)
        {
            case SlabTier::Small:
                return mLayout.mSlabBytes;
            case SlabTier::Medium:
                return mLayout.mChunkBytes;
            case SlabTier::Large:
                return stride;
        }
        assert(false && "a tier past the three");
        return stride;
    }

    std::uint64_t SlotLedger::getStrideBytes(const ClassIndex of) const
    {
        return mClasses[of].mStride;
    }

    SlabTier SlotLedger::getTier(const ClassIndex of) const
    {
        return mClasses[of].mTier;
    }

    ArenaIndex SlotLedger::getArena(const ClassIndex of) const
    {
        return mClasses[of].mArena;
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
        assert(mClasses[of].mTier == SlabTier::Large && "a block of its own asked for a class that shares slabs");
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
            mCounts.mSlabsFree += piecesPerChunk();
    }

    void SlotLedger::blockRefused(const BlockIndex block)
    {
        Block& refused = mBlocks[block];
        assert(refused.mState == BlockState::Asked && "a block refused that was not asked for");
        refused = Block{};
        --mCounts.mBlocksAsked;
        mFreeBlockRows.free(block);
    }

    bool SlotLedger::isFreeChunk(const Block& block) const
    {
        return block.mState == BlockState::Held && block.mUse == BlockUse::Chunk && block.mWhole.isNone()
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
            mCounts.mSlabsFree -= piecesPerChunk();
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

    std::optional<std::pair<BlockIndex, std::uint8_t>> SlotLedger::findFreePiece(const ArenaIndex arena) const
    {
        // **A chunk already cut into small slabs first, the fullest of them**, so a free chunk stays whole for a medium
        // class, and the emptiest chunk is the one left to drain.
        std::optional<std::pair<BlockIndex, std::uint8_t>> best;
        std::uint32_t bestUsed = 0;
        std::optional<BlockIndex> whole;
        for (std::uint32_t at = 0; at < mBlocks.size(); ++at)
        {
            const Block& block = mBlocks[BlockIndex(at)];
            if (block.mArena != arena || block.mState != BlockState::Held || block.mUse != BlockUse::Chunk
                || !block.mWhole.isNone())
                continue;
            std::uint32_t used = 0;
            std::optional<std::uint8_t> freePiece;
            for (std::size_t piece = 0; piece < block.mPieces.size(); ++piece)
            {
                if (!block.mPieces[piece].isNone())
                    ++used;
                else if (!freePiece.has_value())
                    freePiece = static_cast<std::uint8_t>(piece);
            }
            if (!freePiece.has_value())
                continue;
            if (used == 0)
            {
                if (!whole.has_value())
                    whole = BlockIndex(at);
                continue;
            }
            if (!best.has_value() || used > bestUsed)
            {
                best = std::pair(BlockIndex(at), *freePiece);
                bestUsed = used;
            }
        }
        if (best.has_value())
            return best;
        if (whole.has_value())
            return std::pair(*whole, std::uint8_t{ 0 });
        return std::nullopt;
    }

    bool SlotLedger::hasRoom(const ClassIndex of) const
    {
        const SizeClass& held = mClasses[of];
        if (!held.mOpen.empty())
            return true;
        switch (held.mTier)
        {
            case SlabTier::Small:
                return findFreePiece(held.mArena).has_value();
            case SlabTier::Medium:
                return freeChunk(held.mArena).has_value();
            case SlabTier::Large:
                return !held.mArrived.empty();
        }
        return false;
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
        slab.mOwners.assign(held.mSlotsPerSlab, SlotOwner{});
        slab.mFree.clear();
        // Descending, so the lowest slot is taken first.
        for (std::uint32_t at = held.mSlotsPerSlab; at > 0; --at)
            slab.mFree.push_back(static_cast<std::uint16_t>(at - 1));
        ++mCounts.mSlabsInClass;
        mCounts.mSlotsFree += held.mSlotsPerSlab;

        Block& in = mBlocks[block];
        if (piece == sWhole)
            in.mWhole = row;
        else
            in.mPieces[piece] = row;
        if (in.mUse == BlockUse::Chunk)
            mCounts.mSlabsFree -= piece == sWhole ? piecesPerChunk() : 1;
        if (held.mTier == SlabTier::Large)
            std::erase(mClasses[of].mArrived, block);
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
            block.mWhole = sNoRow;
        else
            block.mPieces[slab.mPiece] = sNoRow;
        if (block.mUse == BlockUse::Chunk)
            mCounts.mSlabsFree += slab.mPiece == sWhole ? piecesPerChunk() : 1;
        if (slab.mState == SlabState::Draining)
            --mCounts.mSlabsDraining;
        else
            --mCounts.mSlabsInClass;
        mCounts.mSlotsFree -= static_cast<std::uint32_t>(slab.mSlots.size());
        // A large block emptied is its class's to take again, or the device's to have back.
        if (held.mTier == SlabTier::Large)
            held.mArrived.push_back(slab.mBlock);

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
        else
        {
            switch (held.mTier)
            {
                case SlabTier::Small:
                {
                    const auto piece = findFreePiece(held.mArena);
                    chosen = openSlab(of, piece->first, piece->second);
                    break;
                }
                case SlabTier::Medium:
                    chosen = openSlab(of, *freeChunk(held.mArena), sWhole);
                    break;
                case SlabTier::Large:
                    chosen = openSlab(of, held.mArrived.front(), sWhole);
                    break;
            }
        }

        Slab& slab = mSlabs[chosen];
        const std::uint16_t at = slab.mFree.back();
        slab.mFree.pop_back();
        assert(slab.mSlots[at] == SlotState::Free && "a free list naming a slot in use");
        slab.mSlots[at] = SlotState::Reserved;
        slab.mOwners[at] = owner;
        --mCounts.mSlotsFree;
        ++mCounts.mSlotsReserved;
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
        --mCounts.mSlotsReserved;
        ++mCounts.mSlotsLive;
    }

    void SlotLedger::freeSlot(const Slot slot)
    {
        Slab& slab = slabOf(slot);
        slab.mSlots[slot.mAt] = SlotState::Free;
        slab.mFree.push_back(slot.mAt);
        ++mCounts.mSlotsFree;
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
        assert(slabOf(slot).mSlots[slot.mAt] == SlotState::Reserved && "a slot withdrawn that was not reserved");
        --mCounts.mSlotsReserved;
        freeSlot(slot);
    }

    void SlotLedger::leave(const Slot slot)
    {
        Slab& slab = slabOf(slot);
        assert(slab.mSlots[slot.mAt] == SlotState::Live && "a slot left that was not live");
        slab.mSlots[slot.mAt] = SlotState::Leaving;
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
        const std::uint64_t base = slab.mPiece == sWhole ? 0 : std::uint64_t{ slab.mPiece } * mLayout.mSlabBytes;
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

    std::uint32_t SlotLedger::freeSlotsOutside(const ClassIndex of, const SlabIndex slab, const BlockIndex except) const
    {
        std::uint32_t free = 0;
        for (const SlabIndex open : mClasses[of].mOpen)
            if (open != slab && mSlabs[open].mBlock != except)
                free += static_cast<std::uint32_t>(mSlabs[open].mFree.size());
        return free;
    }

    bool SlotLedger::isPinned(const Slab& slab, const OwnerSet& pinned) const
    {
        for (std::size_t slot = 0; slot < slab.mSlots.size(); ++slot)
            if (slab.mSlots[slot] == SlotState::Reserved
                || (slab.mSlots[slot] == SlotState::Live && pinned.holds(slab.mOwners[slot])))
                return true;
        return false;
    }

    bool SlotLedger::packingEmptiesChunk(const ArenaIndex arena, const OwnerSet& pinned)
    {
        std::uint32_t cutChunks = 0;
        bool oneMoves = false;
        std::uint32_t packed = 0;
        mDrainClasses.clear();
        for (const Block& block : mBlocks)
        {
            if (block.mArena != arena || block.mState != BlockState::Held || block.mUse != BlockUse::Chunk
                || !block.mWhole.isNone())
                continue;
            ++cutChunks;
            bool moves = true;
            for (const SlabIndex piece : block.mPieces)
            {
                if (piece.isNone())
                    continue;
                const Slab& slab = mSlabs[piece];
                // A slab that drains has moved what it held: `drainFor` answers pending while one still moves.
                if (slab.mState != SlabState::InClass)
                    continue;
                if (isPinned(slab, pinned))
                {
                    moves = false;
                    ++packed;
                    continue;
                }
                if (mDrainNeed[slab.mClass.at()] == 0)
                    mDrainClasses.push_back(slab.mClass);
                mDrainNeed[slab.mClass.at()]
                    += static_cast<std::uint32_t>(std::ranges::count(slab.mSlots, SlotState::Live));
            }
            oneMoves = oneMoves || moves;
        }
        for (const ClassIndex of : mDrainClasses)
            packed += static_cast<std::uint32_t>(
                ceilDiv(std::exchange(mDrainNeed[of.at()], 0), mClasses[of].mSlotsPerSlab));
        return oneMoves && packed + piecesPerChunk() <= cutChunks * piecesPerChunk();
    }

    DrainAnswer SlotLedger::drainFor(const ArenaIndex arena, const SlabTier tier, const OwnerSet& pinned)
    {
        if (tier == SlabTier::Large)
            return DrainAnswer::None;
        if (tier == SlabTier::Small ? findFreePiece(arena).has_value() : freeChunk(arena).has_value())
            return DrainAnswer::None;

        const auto liveIn = [](const Slab& slab) {
            return static_cast<std::uint32_t>(std::ranges::count(slab.mSlots, SlotState::Live));
        };
        const auto slabsOf = [&](const Block& block, const auto& visit) {
            if (!block.mWhole.isNone())
                visit(block.mWhole);
            for (const SlabIndex piece : block.mPieces)
                if (!piece.isNone())
                    visit(piece);
        };
        const auto isChunkOf = [&](const Block& block) {
            return block.mArena == arena && block.mState == BlockState::Held && block.mUse == BlockUse::Chunk;
        };

        // **One drains already**: a slab whose live slots all moved names nothing to move until a collect frees it,
        // and each hand-over between marked another beside it. While one still moves, nothing is started beside it
        // either, whose need would be weighed against the free slots the first is on its way to.
        bool moving = false;
        bool pieceComes = false;
        bool chunkComes = false;
        for (const Block& block : mBlocks)
        {
            if (!isChunkOf(block))
                continue;
            std::uint32_t draining = 0;
            std::uint32_t inClass = 0;
            slabsOf(block, [&](const SlabIndex row) {
                const Slab& slab = mSlabs[row];
                if (slab.mState != SlabState::Draining)
                {
                    ++inClass;
                    return;
                }
                ++draining;
                moving = moving || liveIn(slab) > 0;
            });
            pieceComes = pieceComes || draining > 0;
            chunkComes = chunkComes || (draining > 0 && inClass == 0);
        }
        if (moving || chunkComes || (pieceComes && tier == SlabTier::Small))
            return DrainAnswer::Pending;

        const auto mark = [&](const SlabIndex row) {
            Slab& slab = mSlabs[row];
            if (slab.mState != SlabState::InClass)
                return;
            slab.mState = SlabState::Draining;
            --mCounts.mSlabsInClass;
            ++mCounts.mSlabsDraining;
            std::erase(mClasses[slab.mClass].mOpen, row);
        };

        // **A slab and a chunk are weighed for either want**: searched a tier at a time, a piece wanted beside medium
        // chunks half empty found nothing to drain, and a chunk wanted beside small slabs half empty neither.
        std::optional<DrainCandidate<SlabIndex>> slab;
        for (std::uint32_t at = 0; at < mSlabs.size(); ++at)
        {
            const Slab& weighed = mSlabs[SlabIndex(at)];
            if (weighed.mState != SlabState::InClass || weighed.mPiece == sWhole)
                continue;
            const SizeClass& held = mClasses[weighed.mClass];
            if (held.mArena != arena)
                continue;
            const std::uint32_t live = liveIn(weighed);
            if (live > freeSlotsOutside(weighed.mClass, SlabIndex(at), sNoRow) || isPinned(weighed, pinned))
                continue;
            const std::uint64_t bytes = std::uint64_t{ live } * held.mStride;
            if (!slab.has_value() || bytes < slab->mBytes)
                slab = DrainCandidate<SlabIndex>{ .mRow = SlabIndex(at), .mBytes = bytes };
        }

        // A chunk: what its slabs hold of each class together must fit that class's free slots outside it, and what
        // does not, the free small slabs of the other chunks, a slab of its class each.
        std::uint32_t freePieces = 0;
        for (const Block& block : mBlocks)
            if (isChunkOf(block) && block.mWhole.isNone())
                freePieces += static_cast<std::uint32_t>(
                    std::ranges::count_if(block.mPieces, [](const SlabIndex piece) { return piece.isNone(); }));

        std::optional<DrainCandidate<BlockIndex>> chunk;
        for (std::uint32_t at = 0; at < mBlocks.size(); ++at)
        {
            const Block& block = mBlocks[BlockIndex(at)];
            if (!isChunkOf(block))
                continue;
            std::uint32_t piecesHere = 0;
            if (block.mWhole.isNone())
                piecesHere = static_cast<std::uint32_t>(
                    std::ranges::count_if(block.mPieces, [](const SlabIndex piece) { return piece.isNone(); }));
            std::uint64_t bytes = 0;
            bool fits = true;
            mDrainClasses.clear();
            slabsOf(block, [&](const SlabIndex row) {
                const Slab& weighed = mSlabs[row];
                fits = fits && !isPinned(weighed, pinned);
                const std::uint32_t live = liveIn(weighed);
                if (live == 0)
                    return;
                bytes += std::uint64_t{ live } * mClasses[weighed.mClass].mStride;
                if (mDrainNeed[weighed.mClass.at()] == 0)
                    mDrainClasses.push_back(weighed.mClass);
                mDrainNeed[weighed.mClass.at()] += live;
            });
            std::uint32_t piecesWanted = 0;
            for (const ClassIndex of : mDrainClasses)
            {
                const std::uint32_t need = std::exchange(mDrainNeed[of.at()], 0);
                const std::uint32_t outside = freeSlotsOutside(of, sNoRow, BlockIndex(at));
                if (need <= outside)
                    continue;
                const SizeClass& held = mClasses[of];
                if (held.mTier != SlabTier::Small)
                    fits = false;
                else
                    piecesWanted += static_cast<std::uint32_t>(ceilDiv(need - outside, held.mSlotsPerSlab));
            }
            if (!fits || piecesWanted > freePieces - piecesHere)
                continue;
            if (!chunk.has_value() || bytes < chunk->mBytes)
                chunk = DrainCandidate<BlockIndex>{ .mRow = BlockIndex(at), .mBytes = bytes };
        }

        const bool takesChunk
            = chunk.has_value() && (tier == SlabTier::Medium || !slab.has_value() || chunk->mBytes < slab->mBytes);
        if (takesChunk)
        {
            slabsOf(mBlocks[chunk->mRow], mark);
            return DrainAnswer::Started;
        }
        if (!slab.has_value())
            return DrainAnswer::None;
        if (tier == SlabTier::Medium)
        {
            if (!packingEmptiesChunk(arena, pinned))
                return DrainAnswer::None;
            // A piece on its way is what a chunk wanted waits for: the next weighing counts it free.
            if (pieceComes)
                return DrainAnswer::Pending;
        }
        mark(slab->mRow);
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
        Slab& slab = slabOf(slot);
        assert(slab.mState == SlabState::Draining && "a drain abandoned that was not draining");
        slab.mState = SlabState::InClass;
        --mCounts.mSlabsDraining;
        ++mCounts.mSlabsInClass;
        if (!slab.mFree.empty())
            mClasses[slab.mClass].mOpen.push_back(slot.mSlab);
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
                if (block.mUse == BlockUse::Chunk && block.mWhole.isNone())
                    counts.mSlabsFree += static_cast<std::uint32_t>(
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
            for (const std::uint16_t slot : slab.mFree)
                if (slab.mSlots[slot] != SlotState::Free)
                    return false;
            const bool open = std::ranges::find(held.mOpen, SlabIndex(at)) != held.mOpen.end();
            if (open != (slab.mState == SlabState::InClass && free > 0))
                return false;
            const Block& block = mBlocks[slab.mBlock];
            const SlabIndex named = slab.mPiece == sWhole ? block.mWhole : block.mPieces[slab.mPiece];
            if (named != SlabIndex(at) || block.mState != BlockState::Held)
                return false;
            retiring += static_cast<std::uint32_t>(std::ranges::count(slab.mSlots, SlotState::Retiring));
        }
        return retiring == mRetiring.size() && recount() == mCounts;
    }
}
