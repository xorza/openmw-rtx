#include "residencyblocks.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <utility>

#include "residencydevice.hpp"
#include "residencyplan.hpp"

namespace Rtx
{
    std::uint64_t ArenaBlocks::capUnder(const std::uint64_t deviceCapBytes) const
    {
        return mRefusal.has_value() && mRefusal->mFramesLeft > 0 ? std::min(deviceCapBytes, mRefusal->mHeldBytes)
                                                                 : deviceCapBytes;
    }

    void ArenaBlocks::refused(const std::uint64_t heldBytes)
    {
        const std::uint32_t period = mRefusal.has_value() ? std::min(2 * mRefusal->mPeriod, sAskAgainMost) : 1;
        mRefusal = Refusal{ .mHeldBytes = heldBytes, .mPeriod = period, .mFramesLeft = period };
    }

    void ArenaBlocks::close(const Closing& closing)
    {
        SlotLedger& ledger = closing.mLedger;
        const SlotLayout& layout = ledger.getLayout();
        const PlanCounts& counts = closing.mCounts;

        // How many blocks this close may ask: any number, none while a refusal's wait lasts or the block asked after
        // it is unanswered, and one once the wait is over.
        std::uint32_t asks = ~std::uint32_t{ 0 };
        if (mRefusal.has_value())
        {
            asks = mRefusal->mFramesLeft == 0 && !mRefusal->mAsked ? 1 : 0;
            mRefusal->mFramesLeft -= mRefusal->mFramesLeft > 0 ? 1 : 0;
        }
        const auto ask = [&](const BlockIndex block, const ArenaIndex arena) {
            closing.mDevice.acquireBlock(block, arena, ledger.getBlockBytes(block));
            --asks;
            if (mRefusal.has_value())
                mRefusal->mAsked = true;
        };
        const auto give = [&](const BlockIndex block) {
            closing.mDevice.releaseBlock(block);
            ledger.blockReleased(block);
        };

        // **A chunk is asked as the plan needs it**, where the plan stands in more chunks than the arena holds and has
        // asked; a free chunk is given back only while what is held stands past the cap and a chunk past the plan,
        // and where none is free one drains.
        // **Past the plan by one, the transit chunk** (the cap's `transit`), where an operation found no room and
        // nothing could drain to make it: the arena holds the plan's chunks, but of other slabs than it now wants, as
        // a lowering's destination of a smaller class beside a full chunk of its source's. Its source retires, and the
        // chunk it emptied goes back.
        for (std::size_t place = 0; place < layout.mArenaOf.size(); ++place)
        {
            const ArenaIndex arena = layout.mArenaOf[place];
            if (layout.placeOf(arena) != place)
                continue;
            const std::uint64_t chunks = std::uint64_t{ ledger.getChunkCount(arena) } * layout.mChunkBytes;
            // **And past it while the cap has room**: what the plan counts is the slots it gives, and the slabs a class
            // holds past those are holes no drain could empty, a view's slots among them; the handheld's flight stood
            // at the plan and one beside it while a hundred meshes waited for good.
            // **What gives memory back never waits on the cap**: a lowering's or a tight copy's destination is asked
            // its chunk wherever nothing could drain to make it, as a kernel keeps a reserve for the paths that free;
            // held to the cap, it waited for the room its own source held. **Bounded by the plan**: a chunk is asked
            // for a class the plan gives slots it has no slab for, one a close, so the arena comes to no more than
            // the plan's chunks beside what stands.
            const std::optional<RoomUse> wanted = std::exchange(mTransitWanted[place], std::nullopt);
            const bool transit = wanted == RoomUse::Gives
                || (wanted == RoomUse::Takes
                    && (counts.chunkBytesIn(arena) + layout.mChunkBytes > chunks
                        || ledger.count().mBytesHeld + layout.mChunkBytes <= closing.mCapBytes));
            if (counts.chunkBytesIn(arena) > chunks || transit)
            {
                if (asks > 0)
                    ask(ledger.askChunk(arena), arena);
            }
            else if (counts.chunkBytesIn(arena) + layout.mChunkBytes <= chunks
                && ledger.count().mBytesHeld > closing.mCapBytes)
            {
                // **Where none is free, a chunk drains**: a lowering stands where it found room, the transit chunk
                // among it, and the chunks it left kept the slabs it did not touch, so the arena stood a chunk past
                // its plan and its cap with no chunk free and nothing wanting the room that would have drained one.
                if (const std::optional<BlockIndex> free = ledger.freeChunk(arena))
                    give(*free);
                else
                    ledger.drainFor(arena, layout.piecesPerChunk(), closing.mPinned);
            }
        }

        for (std::uint32_t at = 0; at < ledger.getClassCount(); ++at)
        {
            const ClassIndex of(at);
            if (!ledger.isLarge(of))
                continue;
            // A block of its own for each large slot the plan gives that has none.
            for (std::uint32_t held = ledger.getLargeBlockCount(of); held < counts.countOf(of) && asks > 0; ++held)
                ask(ledger.askLarge(of), ledger.getArena(of));
            // **A block of its own goes back as soon as the plan gives its class no slot for it and the arena holds
            // past the cap**, whatever the chunks stand at: it waited for a chunk to be spare, which a plan at its cap
            // never has, so a texture lowered out of its block left the block held for good.
            while (ledger.getLargeBlockCount(of) > counts.countOf(of) && ledger.count().mBytesHeld > closing.mCapBytes)
            {
                const std::optional<BlockIndex> free = ledger.freeLargeBlock(of);
                if (!free.has_value())
                    break;
                give(*free);
            }
        }
    }
}
