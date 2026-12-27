#pragma once

#include <algorithm>
#include <array>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <span>
#include <type_traits>
#include <utility>
#include <vector>

#include <components/rtx/common/holdtier.hpp>
#include <components/rtx/common/index.hpp>

#include "rowspan.hpp"

namespace Rtx
{
    /// The slots of a table that nothing stands in. The lowest is what a take answers with, never
    /// the last one freed: `Rtx::Identity` hashes by address, so a sweep retires in whatever order
    /// the allocator left its map in, and a list taken from the back would hand the same live set
    /// different slots in two processes, which `omw repeat` catches. Its own type because
    /// `GuiTextures` keeps a slot's read-back buffer across its tenants, where `SlotRows::take`
    /// replaces a row whole. A byte per slot says whether it is on the heap, so
    /// a slot freed twice is an assert here and not two entries the heap hands out as two slots.
    ///
    /// @tparam I the table's row (`RowIndex`).
    template <class I>
    class SlotPool
    {
    public:
        /// A free slot, or none where there is none and the caller has to append.
        I take()
        {
            if (mFree.empty())
                return sNoRow;

            std::pop_heap(mFree.begin(), mFree.end(), std::greater<>());
            const I index = mFree.back();
            mFree.pop_back();
            mIsFree[index.at()] = 0;

            return index;
        }

        /// Puts `slot` back, so the next `take` may answer with it. The only way onto the list, or
        /// it is no heap and the pop above answers with whatever the top happens to be.
        void free(const I slot)
        {
            // Grown here and not by the table, as `SlotSet::addMakingRoom` grows: the first free of
            // a slot is after the growth that made it, and a free is not the frame path's busy part.
            assert(!slot.isNone() && "no slot freed");
            if (slot.at() >= mIsFree.size())
                mIsFree.resize(std::size_t{ slot.at() } + 1, 0);
            assert(mIsFree[slot.at()] == 0 && "a slot freed twice");

            mIsFree[slot.at()] = 1;
            mFree.push_back(slot);
            std::push_heap(mFree.begin(), mFree.end(), std::greater<>());
        }

        /// Whether `slot` is on the list — what a caller asks before it gives one back.
        bool isFree(const I slot) const { return slot.at() < mIsFree.size() && mIsFree[slot.at()] != 0; }

        /// How many slots stand empty, which a table subtracts from its length to count what lives.
        std::size_t size() const { return mFree.size(); }

        /// Room for `count` slots on the heap and in the bytes, so no free up to `count` goes to the
        /// allocator.
        void reserve(std::size_t count)
        {
            mFree.reserve(count);
            mIsFree.reserve(count);
        }

    private:
        /// A min-heap of the slots nothing stands in.
        std::vector<I> mFree;

        /// A byte per slot ever freed, set for exactly the slots the heap holds.
        std::vector<std::uint8_t> mIsFree;
    };

    /// The slots of one table that something is true of, in the order they were first named, each
    /// once. The list is what a frame walks and the byte is what keeps a slot named twice from
    /// appearing twice without searching the list — N²/2 comparisons for the N movers of a crowded
    /// cell. Kept together, because apart they fall out of step in the one direction nothing
    /// catches.
    ///
    /// @tparam I the table's row (`RowIndex`).
    template <class I>
    class SlotSet
    {
        /// Where a slot stands. A slot taken out stays on the list as `Removed` until
        /// `compact`, so an `add` before then puts it back where it stood rather than listing it a
        /// second time, and a table may take a slot out and name it again inside one sweep.
        enum class State : std::uint8_t
        {
            Absent,
            Listed,
            Removed,
        };

    public:
        /// Makes room for at least `count` slots, which a table does as it takes one. Never shrinks
        /// the bytes: a table emptied is exactly when the next is about to be filled.
        void grow(std::size_t count)
        {
            if (count > mStates.size())
                mStates.resize(count);
        }

        /// The same, and room in the list for every one of them, so no `add` up to `count` goes to
        /// the allocator: for a set a frame fills, which a load sizes.
        void reserve(std::size_t count)
        {
            grow(count);
            mSlots.reserve(count);
        }

        /// Puts `slot` in the set, once however many times it is named.
        void add(const I slot)
        {
            assert(slot.at() < mStates.size() && "a slot the table has not grown to");
            State& state = mStates[slot.at()];
            if (state == State::Listed)
                return;

            if (state == State::Absent)
                mSlots.push_back(slot);
            else
                --mRemoved;
            state = State::Listed;
        }

        /// The same, for a caller that is told one slot at a time and never sees the table.
        void addMakingRoom(const I slot)
        {
            assert(!slot.isNone() && "no slot listed");
            grow(std::size_t{ slot.at() } + 1);
            add(slot);
        }

        /// Takes `slot` out. The list is left holding it until `compact` runs, because a sweep
        /// takes thousands back and erasing from the middle is that many moves apiece; `getSlots`
        /// will not answer while one is outstanding.
        void remove(const I slot)
        {
            assert(slot.at() < mStates.size() && "a slot the table has not grown to");
            State& state = mStates[slot.at()];
            if (state != State::Listed)
                return;

            state = State::Removed;
            ++mRemoved;
        }

        /// Drops what `remove` took, in one pass over the list rather than one per slot. A table
        /// calls it once its sweep ends, before anything reads the list.
        void compact()
        {
            if (mRemoved == 0)
                return;

            std::erase_if(mSlots, [this](const I slot) {
                State& state = mStates[slot.at()];
                if (state != State::Removed)
                    return false;

                state = State::Absent;
                return true;
            });
            mRemoved = 0;
        }

        /// Whether `slot` is in the set. Answers while a `remove` is outstanding, where `getSlots`
        /// will not: the states are exact from the moment a slot is taken out.
        bool has(const I slot) const { return slot.at() < mStates.size() && mStates[slot.at()] == State::Listed; }

        std::span<const I> getSlots() const
        {
            assert(mRemoved == 0 && "the list was read between a remove and the compact that settles it");
            return mSlots;
        }

        bool empty() const { return getSlots().empty(); }

        /// Empties the set. Only the slots in it are put back, rather than the whole table: a
        /// worldspace is thousands of slots and what a frame names is tens.
        void clear()
        {
            for (const I slot : mSlots)
                mStates[slot.at()] = State::Absent;

            mSlots.clear();
            mRemoved = 0;
        }

    private:
        std::vector<I> mSlots;

        /// A `State` per slot of the table beside it: `Absent` for exactly the slots `mSlots` does
        /// not name.
        std::vector<State> mStates;

        /// How many of `mSlots` are `Removed`.
        std::size_t mRemoved = 0;
    };

    /// What has happened to one slot of a table since the last `clearArrivals`.
    enum class SlotNews : std::uint8_t
    {
        Arrived,
        Freed,
    };

    /// Which slots of one table arrived and which were given back, since a frame last read them. A slot
    /// stands in at most one set and the last word wins: one that arrived and went inside a frame is reported
    /// gone, and one that went and was taken over is reported arrived. A backend then releases a slot it
    /// never built and builds into one it never released, both of which it takes as nothing, and the
    /// hand-over relies on it.
    ///
    /// @tparam I the table's row (`RowIndex`).
    template <class I>
    class SlotChanges
    {
    public:
        /// Makes room for at least `count` slots, which a table does as it takes one.
        void grow(std::size_t count)
        {
            mArrived.grow(count);
            mFreed.grow(count);
        }

        /// `SlotSet::reserve` for both sets.
        void reserve(std::size_t count)
        {
            mArrived.reserve(count);
            mFreed.reserve(count);
        }

        /// Records `slot` as having arrived or gone. The last word wins and the earlier one is
        /// taken back, because what a reader has to know is where the slot stands at the end of the
        /// frame.
        void note(const I slot, const SlotNews what)
        {
            const bool arriving = what == SlotNews::Arrived;
            SlotSet<I>& taking = arriving ? mArrived : mFreed;
            SlotSet<I>& giving = arriving ? mFreed : mArrived;

            giving.remove(slot);
            taking.add(slot);
        }

        /// Settles what `note` took back, once the table's sweep ends and before the lists are read.
        void compact()
        {
            mArrived.compact();
            mFreed.compact();
        }

        std::span<const I> getArrived() const { return mArrived.getSlots(); }
        std::span<const I> getFreed() const { return mFreed.getSlots(); }

        /// Empties both sets.
        void clearArrivals()
        {
            mArrived.clear();
            mFreed.clear();
        }

    private:
        SlotSet<I> mArrived;
        SlotSet<I> mFreed;
    };

    /// A table of fixed-size rows: the rows and the slots nothing stands in. A slot is never moved
    /// and never closed up — a mesh index names a bottom-level acceleration structure and a texture
    /// index is what a material points at — so a dropped row leaves a hole and the next arrival
    /// takes the lowest one (`SlotPool`). What a freed row holds is the table's business — a mesh
    /// row keeps its last tenant's offsets because a backend walks every slot, a material row is
    /// emptied — so `free` writes nothing.
    ///
    /// @tparam I the table's row (`RowIndex`).
    template <class Row, class I>
    class SlotRows
    {
    public:
        std::size_t size() const { return mRows.size(); }

        /// How many slots hold a row.
        std::size_t getLiveCount() const { return mRows.size() - mFree.size(); }

        /// How many rows were ever freed, which is what says how many went between two looks.
        std::uint64_t getFreedCount() const { return mFreedCount; }

        RowSpan<const Row, I> getRows() const { return RowSpan<const Row, I>(std::span<const Row>(mRows)); }

        /// Room for `count` rows, so no take up to `count` moves the rows: a table that grows past
        /// its room copies every row on the frame that does it.
        void reserve(std::size_t count)
        {
            mRows.reserve(count);
            mFree.reserve(count);
        }

        /// Whether `slot` holds a row: what an index into this table has to name to mean anything,
        /// and what a placement's mesh or material is checked against. Asked of the free list, which
        /// keeps a byte per slot for it, so the answer has one source.
        bool isLive(const I slot) const
        {
            assert(slot.at() < mRows.size());
            return !mFree.isFree(slot);
        }

        const Row& at(const I slot) const
        {
            assert(slot.at() < mRows.size());
            return mRows[slot.at()];
        }

        Row& at(const I slot)
        {
            assert(slot.at() < mRows.size());
            return mRows[slot.at()];
        }

        /// Puts `row` in a free slot, or in a new one. Everything a table knows about a slot is in
        /// the row, so nothing beside the rows has to follow a growth. By value and moved in, so a
        /// row that owns a name is built once.
        I take(Row row)
        {
            const I index = mFree.take();
            if (index.isNone())
            {
                mRows.push_back(std::move(row));
                return I(static_cast<std::uint32_t>(mRows.size() - 1));
            }

            mRows[index.at()] = std::move(row);
            return index;
        }

        /// Puts `slot` back. What its row now holds is the caller's to have decided.
        void free(const I slot)
        {
            assert(slot.at() < mRows.size());
            assert(isLive(slot) && "a slot freed twice");
            mFree.free(slot);
            ++mFreedCount;
        }

    private:
        std::vector<Row> mRows;

        SlotPool<I> mFree;

        std::uint64_t mFreedCount = 0;
    };

    /// `SlotRows` for rows other rows hold, with how many hold each, and the table frees the row the
    /// drop after which nothing holds it: a rig is held by the meshes on it. A placement is held by
    /// nothing, and its table is a `SlotRows`.
    ///
    /// A base, readers public and the rest protected: a table's rows go in through its own `add` and
    /// out through its own drop, since the table alone knows what a freed row holds and what it gives
    /// back. Named apart from the tables' own `take`, `hold` and `drop`, which would hide them.
    ///
    /// @tparam I the table's row (`RowIndex`).
    template <class Row, class I>
    class CountedRows
    {
    public:
        std::size_t size() const { return mRows.size(); }
        std::size_t getLiveCount() const { return mRows.getLiveCount(); }
        std::uint64_t getFreedCount() const { return mRows.getFreedCount(); }
        bool isLive(const I slot) const { return mRows.isLive(slot); }
        RowSpan<const Row, I> getRows() const { return mRows.getRows(); }

        std::uint32_t getHolds(const I slot) const
        {
            assert(slot.at() < mHolds.size());
            return mHolds[slot.at()];
        }

    protected:
        const Row& rowAt(const I slot) const { return mRows.at(slot); }
        Row& rowAt(const I slot) { return mRows.at(slot); }

        /// `SlotRows::reserve`, and the holds beside the rows.
        void reserveRows(std::size_t count)
        {
            mRows.reserve(count);
            mHolds.reserve(count);
        }

        /// `SlotRows::take`, the slot arriving with no holds: the caller holds it before anything
        /// can drop it.
        I takeRow(Row row)
        {
            const I index = mRows.take(std::move(row));
            if (index.at() == mHolds.size())
                mHolds.push_back(0);

            assert(mHolds[index.at()] == 0 && "a free slot something still holds");
            return index;
        }

        void freeRow(const I slot)
        {
            assert(mHolds[slot.at()] == 0 && "a slot freed while something holds it");
            mRows.free(slot);
        }

        void holdRow(const I slot)
        {
            assert(isLive(slot) && "a hold on a slot nothing stands in");
            ++mHolds[slot.at()];
        }

        /// Counts one holder off `slot`, and says whether that was the last, which is where the table frees the row.
        bool dropRow(const I slot)
        {
            assert(slot.at() < mHolds.size());
            assert(mHolds[slot.at()] > 0 && "a slot given back more often than it was held");
            return --mHolds[slot.at()] == 0;
        }

    private:
        SlotRows<Row, I> mRows;

        /// How many things hold each row, parallel to the rows.
        std::vector<std::uint32_t> mHolds;
    };

    /// `SlotRows` for rows other rows hold, each hold stating a tier (`HoldTier`), counted a tier, so a row's tier is
    /// the best any hold on it states: a texture is held by materials, a material by the identity that met it and the
    /// placements wearing it, a mesh by its identity and the placements standing on it. The table frees the row the
    /// drop after which nothing holds it at any tier. **How many hold a row is the sum of its tiers**, and no count
    /// kept beside them.
    ///
    /// A base, readers public and the rest protected, as `CountedRows` is and for its reason.
    ///
    /// @tparam I the table's row (`RowIndex`).
    template <class Row, class I>
    class HeldRows
    {
    public:
        std::size_t size() const { return mRows.size(); }
        std::size_t getLiveCount() const { return mRows.getLiveCount(); }
        std::uint64_t getFreedCount() const { return mRows.getFreedCount(); }
        bool isLive(const I slot) const { return mRows.isLive(slot); }
        RowSpan<const Row, I> getRows() const { return mRows.getRows(); }

        /// How many things hold `slot`, at every tier together.
        std::uint32_t getHolds(const I slot) const
        {
            assert(slot.at() < mByTier.size());
            std::uint32_t holds = 0;
            for (const std::uint32_t ofTier : mByTier[slot.at()])
                holds += ofTier;
            return holds;
        }

        /// The best tier any hold on `slot` states, `Unheld` where none holds it.
        HoldTier getTier(const I slot) const
        {
            assert(slot.at() < mByTier.size());
            const std::array<std::uint32_t, sHoldTierCount>& byTier = mByTier[slot.at()];
            for (std::size_t tier = 0; tier < sHoldTierCount; ++tier)
                if (byTier[tier] > 0)
                    return static_cast<HoldTier>(tier);
            return HoldTier::Unheld;
        }

    protected:
        const Row& rowAt(const I slot) const { return mRows.at(slot); }
        Row& rowAt(const I slot) { return mRows.at(slot); }

        /// `SlotRows::reserve`, and the tiers beside the rows.
        void reserveRows(std::size_t count)
        {
            mRows.reserve(count);
            mByTier.reserve(count);
        }

        /// `SlotRows::take`, the slot arriving with no holds: the caller holds it before anything can drop it.
        I takeRow(Row row)
        {
            const I index = mRows.take(std::move(row));
            if (index.at() == mByTier.size())
                mByTier.emplace_back();
            assert(getHolds(index) == 0 && "a free slot something still holds");
            return index;
        }

        void freeRow(const I slot)
        {
            assert(getHolds(slot) == 0 && "a slot freed while something holds it");
            mRows.free(slot);
        }

        void holdRow(const I slot, const HoldTier tier)
        {
            assert(isLive(slot) && "a hold on a slot nothing stands in");
            assert(tier != HoldTier::Unheld && "a hold that states no tier");
            ++mByTier[slot.at()][static_cast<std::size_t>(tier)];
        }

        /// Counts one holder of `tier` off `slot`, and says whether that was the last of any tier, which is where the
        /// table frees the row.
        bool dropRow(const I slot, const HoldTier tier)
        {
            assert(slot.at() < mByTier.size());
            assert(tier != HoldTier::Unheld && "a hold that states no tier");
            std::uint32_t& ofTier = mByTier[slot.at()][static_cast<std::size_t>(tier)];
            assert(ofTier > 0 && "a slot given back at a tier more often than it was held at it");
            --ofTier;
            return getHolds(slot) == 0;
        }

    private:
        SlotRows<Row, I> mRows;

        /// How many holds stand on a row at each tier, parallel to the rows.
        std::vector<std::array<std::uint32_t, sHoldTierCount>> mByTier;
    };

    /// Orders rows by the key `KeyOf` takes from each, and takes a bare key on either side, so a
    /// `boost::container::flat_set` of rows is searched by the key alone. One type for both the
    /// insertion and the search, so no reader can disagree with another about whether a key is
    /// held — which is what a `std::lower_bound` at each site with a comparator of its own could.
    ///
    /// @tparam Key what a row is ordered by, a type distinct from the row's.
    /// @tparam KeyOf what a row's key is, as a stateless callable taking the row.
    template <class Key, class KeyOf>
    struct KeyedLess
    {
        using is_transparent = void;

        template <class Left, class Right>
        bool operator()(const Left& left, const Right& right) const
        {
            return keyOf(left) < keyOf(right);
        }

    private:
        /// A key as it is, and a row by what `KeyOf` takes from it. By convertibility and not by
        /// overload, because a lookup by a pointer to non-const is a key too, and an overload on
        /// `const Key&` would lose to the row template's exact match there.
        template <class T>
        static Key keyOf(const T& value)
        {
            if constexpr (std::is_convertible_v<const T&, Key>)
                return value;
            else
                return KeyOf{}(value);
        }
    };
}
