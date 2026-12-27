#pragma once

#include <algorithm>
#include <array>
#include <bit>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <utility>
#include <vector>

#include <components/rtx/common/deviceepoch.hpp>
#include <components/rtx/common/index.hpp>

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

    /// How content's memory is cut: chunks of pieces, how many slots a slab holds at the least, the ladder a stride is
    /// rounded up, and which arena each kind stands in.
    ///
    /// **A class's slab is the shortest power-of-two run of pieces that holds `mSlotsLeast` slots**, a chunk at the
    /// most, as the kernel's slab allocator sizes a slab to its objects
    /// ([`slab_min_objects`](https://www.kernel.org/doc/html/latest/admin-guide/mm/slab.html)). **A class a chunk
    /// holds fewer of is large**, each slot a block of its own. A piece for the least strides and a chunk for the
    /// greatest are the two ends of the one rule, where a slab was either: fifteen classes of the handheld's arena
    /// each held a chunk for a handful of textures (`docs/research/2026-12-02-arena-deadlocks-at-the-cap.md`).
    ///
    /// **A piece is a mebibyte, sixty-four to a chunk**, so the slots and not the piece size the slab of every class
    /// from 128 KiB slots up, as mimalloc's 64 KiB slices do under its 32 MiB segment. At 4 MiB, seventy-two classes
    /// of a handful of slots each held a piece and used next to none of it
    /// (`docs/research/2026-12-02-what-the-arena-holds-in-no-slot.md`).
    struct SlotLayout
    {
        std::uint64_t mChunkBytes = std::uint64_t{ 64 } << 20;
        std::uint64_t mPieceBytes = std::uint64_t{ 1 } << 20;
        std::uint32_t mSlotsLeast = 8;
        std::uint32_t mLadderStepCount = 8;
        std::uint32_t mUnitBytes = 256;
        std::array<ArenaIndex, sSlotKindCount> mArenaOf{};

        /// How many pieces a chunk is cut into.
        constexpr std::uint32_t piecesPerChunk() const { return static_cast<std::uint32_t>(mChunkBytes / mPieceBytes); }

        /// How many pieces a slab of slots `stride` long takes, nought for a large class.
        constexpr std::uint32_t slabPiecesFor(const std::uint64_t stride) const
        {
            const std::uint64_t least = stride * mSlotsLeast;
            if (least > mChunkBytes)
                return 0;
            return static_cast<std::uint32_t>(std::bit_ceil((least + mPieceBytes - 1) / mPieceBytes));
        }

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
        /// One slab or several were marked draining.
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

        /// The bytes of every slot that is not free, a stride each: what is held less this stands in no slot, the
        /// free slots, the free pieces and what a slab's strides leave of it.
        std::uint64_t mBytesInSlots = 0;
        std::uint32_t mPiecesFree = 0;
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
    /// reserved, live or retiring; a slab in a class or draining; a block asked, held or gone.
    ///
    /// **A slab stands in an aligned run of its chunk's pieces**, a binary buddy's block: a run of `n` pieces begins at
    /// a multiple of `n`, so two free runs side by side are one of twice the size, and a new slab takes the smallest
    /// free run that holds it, which leaves the larger runs whole.
    ///
    /// **A slot is reserved from `reserve` until the hand-over that issued its operation returned**, and only then
    /// committed: a slab holding a reserved slot is no drain's candidate and `nextToMove` names live slots alone, so
    /// no operation of a hand-over reads what an earlier one of the same hand-over writes.
    class SlotLedger
    {
    public:
        /// Asserts the layout: a chunk a whole number of pieces, both powers of two, a slab of two slots at the least.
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
        ArenaIndex getArena(ClassIndex of) const;

        /// Whether each slot of the class stands in a block of its own, a chunk holding fewer than a slab's least.
        bool isLarge(ClassIndex of) const;

        /// How many pieces a slab of the class takes, nought for a large one, and how many slots it holds.
        std::uint32_t getSlabPieces(ClassIndex of) const;
        std::uint32_t getSlotsPerSlab(ClassIndex of) const;
        std::size_t getClassCount() const { return mClasses.size(); }

        /// Names a block to be acquired: a chunk, or the one a large class's resource stands in.
        [[nodiscard]] BlockIndex askChunk(ArenaIndex arena);
        [[nodiscard]] BlockIndex askLarge(ClassIndex of);

        /// Asked → held: a chunk of free pieces, or one slot.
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

        /// Whether `reserve(of, …)` has a slot: a free slot of the class outside what drains, a free run of pieces a
        /// slab of it takes and no drain empties, or an arrived block for a large class.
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

        /// Whether `slot` is reserved: written by an operation of the hand-over being issued, and not yet committed.
        bool isReserved(Slot slot) const;

        /// Marks draining what must empty for a free run of `pieces` to come in `arena`, a power of two a chunk long
        /// at the most: of every aligned run that size, the slabs standing in it, where what they hold fits the free
        /// slots of its classes elsewhere and new slabs in the free runs outside it, and none holds a reserved slot or
        /// one of an owner `pinned` names; of those, the run whose slabs hold the fewest live bytes. **Whoever else
        /// owns its slots**: each owner moves its own at its next hand-over, which whoever holds a scene owes it while
        /// it holds room up (`Residency::holdsRoom`). **Where no run empties yet, a slab its class has to spare**, the
        /// fewest bytes, only where the slabs packed leave a run that size: its pieces are what the next weighing
        /// fits a run into. **A run's slabs of one class are weighed together**: two slabs of one class each fitted
        /// the room one of them fills, and the drain was given up half way.
        DrainAnswer drainFor(ArenaIndex arena, std::uint32_t pieces, const OwnerSet& pinned);

        /// The next live slot of what drains, lowest slab and slot first; none once nothing live is left in it. And
        /// the next of an owner of `of`, which a hand-over moves past the slots another's must.
        std::optional<Slot> nextToMove() const;
        std::optional<Slot> nextToMove(const OwnerSet& of) const;

        /// Gives the draining slab `slot` stands in back to its class, its free slots open again, and with it every
        /// slab of the run it was emptied for: a drain whose slots' class has no room left elsewhere can never end,
        /// and its own free slots are room that class lacks.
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

            /// The pieces a slab of it takes, nought for a large class, and the slots a slab holds.
            std::uint32_t mSlabPieces = 0;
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

            /// The first piece of its run in its chunk, or `sWhole` for a large block's.
            std::uint8_t mPiece = sWhole;
            ClassIndex mClass = sNoRow;
            std::vector<SlotState> mSlots;
            std::vector<SlotOwner> mOwners;

            /// Its free slots, the last taken first: what it holds is the rest.
            std::vector<std::uint16_t> mFree;

            /// How many of its slots are live and how many reserved, kept as each transition moves one: what a drain
            /// weighs for every slab of an arena.
            std::uint32_t mLive = 0;
            std::uint32_t mReserved = 0;
        };

        struct Block
        {
            BlockState mState = BlockState::Gone;
            BlockUse mUse = BlockUse::Chunk;
            ArenaIndex mArena{};
            std::uint64_t mBytes = 0;
            ClassIndex mLargeClass = sNoRow;

            /// A chunk's slabs by piece, each named at every piece of its run; or a large block's one slab.
            std::vector<SlabIndex> mPieces;
            SlabIndex mWhole = sNoRow;
        };

        /// **The most slots retiring at once**: a scene forgotten retires every slot it stood, its textures and its
        /// structures, each a row an owner packs in twenty-three bits.
        static constexpr std::size_t sRetiringMost = std::size_t{ 1 } << 24;

        std::uint32_t piecesPerChunk() const { return mLayout.piecesPerChunk(); }

        Slab& slabOf(Slot slot);
        const Slab& slabOf(Slot slot) const;

        /// A held chunk of `arena` none of whose pieces is in a class.
        bool isFreeChunk(const Block& block) const;
        bool isChunkOf(const Block& block, ArenaIndex arena) const;

        /// An aligned run of a chunk's pieces: `mPieces` of them, a power of two, from a multiple of it.
        struct Run
        {
            BlockIndex mBlock = sNoRow;
            std::uint32_t mPiece = 0;
            std::uint32_t mPieces = 0;

            std::uint32_t end() const { return mPiece + mPieces; }
            bool overlaps(const Run& other) const
            {
                return mBlock == other.mBlock && mPiece < other.end() && other.mPiece < end();
            }
        };

        /// What a free piece is asked as: one a new slab may open in now, which no slab stands in and no drain
        /// empties; or one free once what drains has gone, a draining slab's among them.
        enum class FreeAs : std::uint8_t
        {
            Now,
            OnceDrained,
        };

        /// How many lengths of run a chunk has at the most, and the free runs of an arena counted by length, each at
        /// the longest it is: a run of `1 << order` pieces at `[order]`.
        static constexpr std::size_t sRunOrderCount = 8;
        using RunCounts = std::array<std::uint32_t, sRunOrderCount>;

        bool isFreeRun(Run run, FreeAs as) const;

        /// Visits the free runs inside `run`, each at its longest: itself, or those of its halves, the lower first.
        template <class Visit>
        void forEachFreeRun(Run run, FreeAs as, const Visit& visit) const;

        /// The free runs inside `run`, and those of every chunk of `arena`, counted by length.
        RunCounts countFreeRuns(Run run, FreeAs as) const;
        RunCounts freeRunsOf(ArenaIndex arena, FreeAs as) const;

        /// A free run of `pieces` in a held chunk of `arena`: of those, the one inside the shortest free run, then in
        /// the fullest chunk, then the lowest, so a longer run stays whole and the emptiest chunk is the one left to
        /// drain.
        std::optional<Run> findFreeRun(ArenaIndex arena, std::uint32_t pieces) const;

        SlabIndex openSlab(ClassIndex of, BlockIndex block, std::uint8_t piece);
        void closeSlab(SlabIndex row);
        void freeSlot(Slot slot);
        BlockIndex takeBlockRow();

        /// Whether `slab` holds a slot no drain may move now: one reserved, which the hand-over being issued writes,
        /// or a live one of an owner `pinned` names.
        bool isPinned(const Slab& slab, const OwnerSet& pinned) const;

        /// Whether what the slabs in `mDrainSlabs` hold fits elsewhere: each class's in its free slots outside them,
        /// and what does not in new slabs, each in one of the free runs counted in `free`.
        bool fitsElsewhere(RunCounts free);

        /// Whether the slabs of `arena`, packed, leave a run of `pieces`: what each class holds in slabs that may
        /// drain, in the fewest slabs of its own, beside the slabs that may not, in `pieces` fewer than the chunks
        /// have, one run that size holding nothing pinned. Short of that, a slab drained frees pieces no such run
        /// comes of.
        bool packingFrees(ArenaIndex arena, std::uint32_t pieces, const OwnerSet& pinned);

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

        /// What a run weighed for a drain must move, a class, the classes it holds and its slabs: kept, so weighing
        /// allocates nothing once warm.
        std::vector<std::uint32_t> mDrainNeed;
        std::vector<ClassIndex> mDrainClasses;
        std::vector<SlabIndex> mDrainSlabs;

        /// **The runs a drain empties, each until no slab stands in it or the drain is given up**: no new slab opens
        /// in one. A slot moved out of a run opened its class's new slab in a free piece of
        /// that same run, the shortest free run there was, and the run never emptied. No two overlap, each holding a
        /// draining slab.
        std::vector<Run> mEmptying;
    };
}
