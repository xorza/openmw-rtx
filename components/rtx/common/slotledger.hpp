#pragma once

#include <algorithm>
#include <array>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <utility>
#include <vector>

#include "deviceepoch.hpp"
#include "index.hpp"
#include "retiring.hpp"
#include "rowspan.hpp"
#include "rowvector.hpp"
#include "slots.hpp"

namespace Rtx
{
    /// What a slot holds: an image binds into a range, a structure stands in a buffer. The two never share a slab,
    /// which keeps a device's buffer and image granularity out of the arithmetic.
    enum class SlotKind : std::uint8_t
    {
        Image,
        Buffer,
    };

    inline constexpr std::size_t sSlotKindCount = 2;

    /// How a class's slots are cut: many to a small slab, a few to a medium slab that is a whole chunk, or one to a
    /// block of its own.
    enum class SlabTier : std::uint8_t
    {
        Small,
        Medium,
        Large,
    };

    struct SizeClassRows;
    struct SlabRows;
    struct BlockRows;
    using ClassIndex = RowIndex<SizeClassRows>;
    using SlabIndex = RowIndex<SlabRows>;
    using BlockIndex = RowIndex<BlockRows>;

    /// One memory of the device that content stands in, as the backend numbers them (`SceneHolder::arenaOf`).
    enum class ArenaIndex : std::uint8_t
    {
    };

    /// Device bytes by name: `stride * mAt` into slab `mSlab`. None where `mSlab` is no row.
    struct Slot
    {
        SlabIndex mSlab = sNoRow;
        std::uint16_t mAt = 0;

        friend bool operator==(const Slot&, const Slot&) = default;
    };

    /// Whose a slot is, as its owner packs it: what a drain hands back for the owner to move.
    enum class SlotOwner : std::uint32_t
    {
    };

    /// How content's memory is cut: chunks of slabs, the strides that bound each tier, the ladder a stride is rounded
    /// up, and which arena each kind stands in.
    struct SlotLayout
    {
        std::uint64_t mChunkBytes = std::uint64_t{ 64 } << 20;
        std::uint64_t mSlabBytes = std::uint64_t{ 4 } << 20;
        std::uint64_t mSmallStrideBytesMost = std::uint64_t{ 512 } << 10;
        std::uint64_t mMediumStrideBytesMost = std::uint64_t{ 8 } << 20;
        std::uint32_t mLadderStepCount = 8;
        std::uint32_t mUnitBytes = 256;
        std::array<ArenaIndex, sSlotKindCount> mArenaOf{};

        /// How many small slabs a chunk is cut into.
        constexpr std::uint32_t piecesPerChunk() const { return static_cast<std::uint32_t>(mChunkBytes / mSlabBytes); }

        /// Where `arena` stands among the layout's, the first kind's that stands in it: what an array a kind long is
        /// indexed by, whether one arena holds both kinds or each its own.
        constexpr std::size_t placeOf(const ArenaIndex arena) const
        {
            std::size_t place = 0;
            while (place < mArenaOf.size() && mArenaOf[place] != arena)
                ++place;
            assert(place < mArenaOf.size() && "an arena the layout has not");
            return place;
        }
    };

    /// What `SlotLedger::drainFor` came to.
    enum class DrainAnswer : std::uint8_t
    {
        /// A slab or a chunk was marked draining.
        Started,

        /// One of that arena drains already, and nothing is started beside it: its room comes once its slots moved
        /// and a collect freed them.
        Pending,

        /// Nothing can be emptied, or a free one stands.
        None,
    };

    /// Some of the owners of slots: those whose bits under `mMask` are one of `mValues`, none for an empty list. What
    /// a drain is told no hand-over moves (`SlotLedger::drainFor`), and whose slots a hand-over asks to move
    /// (`SlotLedger::nextToMove`).
    struct OwnerSet
    {
        std::uint32_t mMask = 0;
        std::span<const std::uint32_t> mValues{};

        bool holds(const SlotOwner owner) const
        {
            return std::ranges::find(mValues, static_cast<std::uint32_t>(owner) & mMask) != mValues.end();
        }
    };

    /// What the ledger holds, by state: what a report says and a test reads. Kept as each transition moves it.
    struct SlotCounts
    {
        std::uint32_t mBlocksAsked = 0;
        std::uint32_t mBlocksHeld = 0;
        std::uint64_t mBytesHeld = 0;
        std::uint32_t mSlabsFree = 0;
        std::uint32_t mSlabsInClass = 0;
        std::uint32_t mSlabsDraining = 0;
        std::uint32_t mSlotsFree = 0;
        std::uint32_t mSlotsReserved = 0;
        std::uint32_t mSlotsLive = 0;
        std::uint32_t mSlotsRetiring = 0;

        friend bool operator==(const SlotCounts&, const SlotCounts&) = default;
    };

    /// **Which slot of which slab of which block of device memory content stands in, and in what state**: the one
    /// record of it, in the core, with no device and no scene (`docs/architecture.md`, "Content's memory"). The slab
    /// allocator (Bonwick 1994) over chunks, as the kernel, jemalloc and memcached run it: every slot of a class is the
    /// same size, so a free slot serves any request of its class and "does it fit" is a comparison of counts. The
    /// backend maps a slot to bytes and counts nothing.
    ///
    /// Every state is a closed set with one function a transition, each asserting the state it leaves. A slot is free,
    /// reserved, live or retiring; a slab free, in a class, or draining; a block asked, held or gone.
    ///
    /// **A slot is reserved from `reserve` until the hand-over that issued its operation returned**, and only then
    /// committed: a slab holding a reserved slot is no drain's candidate and `nextToMove` names live slots alone, so
    /// no operation of a hand-over reads what an earlier one of the same hand-over writes.
    class SlotLedger
    {
    public:
        /// Asserts the layout: a chunk a whole number of slabs, both powers of two, the tiers rising.
        explicit SlotLedger(const SlotLayout& layout);

        SlotLedger(const SlotLedger&) = delete;
        SlotLedger& operator=(const SlotLedger&) = delete;
        ~SlotLedger() = default;

        /// The stride a resource of `bytes` at `alignment` stands at: its size rounded up a ladder of
        /// `mLadderStepCount` steps an octave in units of `mUnitBytes`, then up to `alignment`.
        static std::uint64_t strideFor(const SlotLayout& layout, std::uint64_t bytes, std::uint64_t alignment);

        /// The class a resource of `bytes` at `alignment` stands in, made where new.
        ClassIndex classOf(SlotKind kind, std::uint64_t bytes, std::uint64_t alignment);
        std::uint64_t getStrideBytes(ClassIndex of) const;
        SlabTier getTier(ClassIndex of) const;
        ArenaIndex getArena(ClassIndex of) const;
        std::uint32_t getSlotsPerSlab(ClassIndex of) const;
        std::size_t getClassCount() const { return mClasses.size(); }

        /// Names a block to be acquired: a chunk, or the one a large class's resource stands in.
        [[nodiscard]] BlockIndex askChunk(ArenaIndex arena);
        [[nodiscard]] BlockIndex askLarge(ClassIndex of);

        /// Asked → held: sixteen free slabs, or one slot.
        void blockArrived(BlockIndex block);

        /// Asked → gone: the device had none.
        void blockRefused(BlockIndex block);

        /// A held chunk of `arena` none of whose pieces is in a class, the lowest, or none.
        std::optional<BlockIndex> freeChunk(ArenaIndex arena) const;

        /// A block of `of`'s own that arrived and nothing stands in, or none.
        std::optional<BlockIndex> freeLargeBlock(ClassIndex of) const;

        /// Held → gone: asserts it free.
        void blockReleased(BlockIndex block);

        std::uint64_t getBlockBytes(BlockIndex block) const;

        /// How many chunks of `arena` are asked or held, and how many blocks of its own `of` has asked or holds.
        std::uint32_t getChunkCount(ArenaIndex arena) const;

        /// Whether a chunk of `arena` is asked and not yet answered: room on its way.
        bool isChunkAsked(ArenaIndex arena) const;
        std::uint32_t getLargeBlockCount(ClassIndex of) const;

        const SlotLayout& getLayout() const { return mLayout; }

        /// Whether `reserve(of, …)` has a slot: a free slot of the class outside what drains, a free slab, a free
        /// chunk for a medium class, an arrived block for a large one.
        bool hasRoom(ClassIndex of) const;

        /// A free slot of the class, reserved for `owner`: in the fullest slab of the class with one, so the emptiest
        /// is left to drain; else in a new slab. Asserts `hasRoom`.
        [[nodiscard]] Slot reserve(ClassIndex of, SlotOwner owner);

        /// Reserved → live.
        void commit(Slot slot);

        /// Reserved → free: an operation withdrawn before it rode.
        void unreserve(Slot slot);

        /// Live → leaving: an operation the hand-over being issued carries reads it for the last time, so nothing
        /// moves it or counts it as what a drain must move, though the epoch it is read in is not known yet.
        void leave(Slot slot);

        /// Leaving → retiring, until the device has finished `until`.
        void retire(Slot slot, DeviceEpoch until);

        /// Retiring → free for every slot retired at or before `finished`; a slab with no slot left goes back to the
        /// pool, and a chunk none of whose slabs is in a class is a free block.
        void collect(DeviceEpoch finished);

        /// Where a slot stands: its block, and its offset in it.
        BlockIndex getBlockOf(Slot slot) const;
        std::uint64_t getOffsetOf(Slot slot) const;
        ClassIndex getClassOf(Slot slot) const;
        SlotOwner getOwnerOf(Slot slot) const;

        /// Marks draining what must empty for a free slab of `tier` to come in `arena`: of what can be emptied into
        /// free slots of its classes and free slabs elsewhere, and holds no reserved slot and none of an owner
        /// `pinned` names, what holds the fewest live bytes. **Whoever else owns its slots**: each owner moves its own
        /// at its next hand-over, which whoever holds a scene owes it while it holds room up
        /// (`Residency::holdsRoom`). **A small slab and a chunk are weighed for either want**: a piece wanted comes of
        /// a slab emptied or of a chunk, whichever moves less; a chunk wanted comes of a chunk emptied, and where none
        /// empties yet, of the small slabs packed a slab at a time, only where their packing empties one. **A chunk's
        /// slabs are weighed together, a class at a time**: two slabs of one class each fitted the room one of them
        /// fills, and the drain was given up half way.
        DrainAnswer drainFor(ArenaIndex arena, SlabTier tier, const OwnerSet& pinned);

        /// The next live slot of what drains, lowest slab and slot first; none once nothing live is left in it. And
        /// the next of an owner of `of`, which a hand-over moves past the slots another's must.
        std::optional<Slot> nextToMove() const;
        std::optional<Slot> nextToMove(const OwnerSet& of) const;

        /// Gives the draining slab `slot` stands in back to its class, its free slots open again: a drain whose slots'
        /// class has no room left elsewhere can never end, and its own free slots are room that class lacks.
        void abandonDrain(Slot slot);

        const SlotCounts& count() const { return mCounts; }

        /// Every slot in one state, and every count its sum: what a debug build asks once a frame, and a test.
        bool isConsistent() const;

    private:
        enum class SlotState : std::uint8_t
        {
            Free,
            Reserved,
            Live,
            Leaving,
            Retiring,
        };

        enum class SlabState : std::uint8_t
        {
            Unused,
            InClass,
            Draining,
        };

        enum class BlockState : std::uint8_t
        {
            Gone,
            Asked,
            Held,
        };

        enum class BlockUse : std::uint8_t
        {
            Chunk,
            Large,
        };

        static constexpr std::uint8_t sWhole = 0xFF;

        struct SizeClass
        {
            SlotKind mKind = SlotKind::Image;
            ArenaIndex mArena{};
            std::uint64_t mStride = 0;
            SlabTier mTier = SlabTier::Small;
            std::uint32_t mSlotsPerSlab = 0;

            /// Its slabs with a free slot that do not drain, in no order: a reserve takes the fullest.
            std::vector<SlabIndex> mOpen;

            /// Its large blocks arrived and not yet in use.
            std::vector<BlockIndex> mArrived;
        };

        struct Slab
        {
            SlabState mState = SlabState::Unused;
            BlockIndex mBlock = sNoRow;

            /// Its place in its chunk, or `sWhole` for a medium slab or a large block's.
            std::uint8_t mPiece = sWhole;
            ClassIndex mClass = sNoRow;
            std::vector<SlotState> mSlots;
            std::vector<SlotOwner> mOwners;

            /// Its free slots, the last taken first: what it holds is the rest.
            std::vector<std::uint16_t> mFree;
        };

        struct Block
        {
            BlockState mState = BlockState::Gone;
            BlockUse mUse = BlockUse::Chunk;
            ArenaIndex mArena{};
            std::uint64_t mBytes = 0;
            ClassIndex mLargeClass = sNoRow;

            /// A chunk's small slabs by place, or one whole slab: a medium class's or a large block's.
            std::vector<SlabIndex> mPieces;
            SlabIndex mWhole = sNoRow;
        };

        /// **The most slots retiring at once**: a scene forgotten retires every slot it stood, its textures and its
        /// structures, each a row an owner packs in twenty-three bits.
        static constexpr std::size_t sRetiringMost = std::size_t{ 1 } << 24;

        std::uint32_t piecesPerChunk() const { return mLayout.piecesPerChunk(); }
        std::uint64_t slabBytesOf(SlabTier tier, std::uint64_t stride) const;

        Slab& slabOf(Slot slot);
        const Slab& slabOf(Slot slot) const;

        /// A held chunk of `arena` none of whose pieces is in a class.
        bool isFreeChunk(const Block& block) const;

        /// A small slab's place free in a held chunk of `arena`, the fullest chunk first, or none.
        std::optional<std::pair<BlockIndex, std::uint8_t>> findFreePiece(ArenaIndex arena) const;

        SlabIndex openSlab(ClassIndex of, BlockIndex block, std::uint8_t piece);
        void closeSlab(SlabIndex row);
        void freeSlot(Slot slot);
        BlockIndex takeBlockRow();

        /// The free slots `of` has outside `slab` and outside the block `except`: where what a drain empties goes.
        std::uint32_t freeSlotsOutside(ClassIndex of, SlabIndex slab, BlockIndex except) const;

        /// Whether `slab` holds a slot no drain may move now: one reserved, which the hand-over being issued writes,
        /// or a live one of an owner `pinned` names.
        bool isPinned(const Slab& slab, const OwnerSet& pinned) const;

        /// Whether the small slabs of `arena`, packed, leave one of its cut chunks empty: what each class holds in
        /// slabs that may drain, in the fewest slabs of its own, beside the slabs that may not, in a chunk's worth of
        /// pieces fewer than the cut chunks have, one of those chunks holding nothing pinned. Short of that, a slab
        /// drained for a chunk frees a piece no chunk comes of.
        bool packingEmptiesChunk(ArenaIndex arena, const OwnerSet& pinned);

        /// What `count` answers, counted afresh from every block and slot: what `isConsistent` holds the running
        /// counts to.
        SlotCounts recount() const;

        SlotLayout mLayout;
        RowVector<SizeClass, ClassIndex> mClasses;
        RowVector<Slab, SlabIndex> mSlabs;

        /// The rows nothing stands in, the lowest taken first, so two processes asking alike name their slabs and
        /// their blocks alike.
        SlotPool<SlabIndex> mFreeSlabRows;
        RowVector<Block, BlockIndex> mBlocks;
        SlotPool<BlockIndex> mFreeBlockRows;
        Retiring<Slot> mRetiring{ sRetiringMost };
        DeviceEpoch mLastRetired;
        SlotCounts mCounts;

        /// What a chunk weighed for a drain must move, a class, and the classes it holds: kept, so weighing allocates
        /// nothing once warm.
        std::vector<std::uint32_t> mDrainNeed;
        std::vector<ClassIndex> mDrainClasses;
    };
}
