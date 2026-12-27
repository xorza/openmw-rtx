#pragma once

#include <cassert>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

#include <components/rtx/common/index.hpp>
#include <components/rtx/containers/slots.hpp>

#include "restqueue.hpp"

namespace Rtx
{
    /// **The rows residency stands**, the textures and the meshes: held by tier, each slot's tenant numbered, the
    /// device's word on each kept in its row, and laid to rest where nothing holds a row the device still stands.
    /// What a rest, a wake, the settling and the standing flag are is written here once; what a table counts
    /// beside a rest and what a release gives back stay the table's, which alone knows them.
    ///
    /// @tparam Row has a `RestPlace<I> mRest` and a `bool mStands`.
    /// @tparam I the table's row (`RowIndex`).
    template <class Row, class I>
        requires requires(Row row) {
            { row.mRest } -> std::same_as<RestPlace<I>&>;
            { row.mStands } -> std::same_as<bool&>;
        }
    class ResidentRows : public HeldRows<Row, I>
    {
        using Held = HeldRows<Row, I>;

    public:
        /// **Which tenant `slot` has**, raised as the slot is freed: what a ticket or an operation issued for a row
        /// carries, so what arrives for a tenant that left is dropped in one place, where an image's address
        /// compared or nothing at all guarded a slot taken over.
        std::uint32_t generationOf(const I slot) const
        {
            assert(slot.at() < mGenerations.size());
            return mGenerations[slot.at()];
        }

        /// Says whether the device stands `row`, residency's word after a hand-over: what lets a row rest once
        /// nothing names it.
        void setStanding(const I row, const bool stands)
        {
            assert(this->isLive(row) && "a row said to stand that the table holds no more");
            this->rowAt(row).mStands = stands;
        }

        /// Says the device stands no row (`SceneDesc::standNothing`).
        void standNothing()
        {
            for (std::uint32_t at = 0; at < this->size(); ++at)
                if (const I row(at); this->isLive(row))
                    this->rowAt(row).mStands = false;
        }

        /// The rows that rest, oldest first (`RestQueue`): how many, and the order, each row's `mRest.mAfter`
        /// carrying it on.
        const RestQueue<I>& getResting() const { return mResting; }

        /// Files the rows that came to rest since the last, by their slots, after every row already filed.
        void settleResting() { mResting.settle(placeOf()); }

        /// The row that has rested longest of those `releasable` answers, the batch filed first, or `sNoRow`.
        template <std::predicate<const Row&> Releasable>
        I oldestResting(Releasable releasable)
        {
            settleResting();
            for (I row = mResting.first(); row != sNoRow; row = this->rowAt(row).mRest.mAfter)
                if (releasable(std::as_const(this->rowAt(row))))
                    return row;
            return sNoRow;
        }

    protected:
        /// `HeldRows::reserveRows`, and the tenants and the rest beside the rows.
        void reserveRows(std::size_t count)
        {
            Held::reserveRows(count);
            mGenerations.reserve(count);
            mResting.reserve(count);
        }

        /// `HeldRows::takeRow`.
        I takeRow(Row row)
        {
            const I index = Held::takeRow(std::move(row));
            if (index.at() == mGenerations.size())
                mGenerations.push_back(0);
            return index;
        }

        void freeRow(const I slot)
        {
            assert(!this->rowAt(slot).mRest.mResting && "a slot freed while it rests");
            Held::freeRow(slot);
            ++mGenerations[slot.at()];
        }

        /// Lays `row` to rest, and takes it back out.
        void restRow(const I row) { mResting.rest(row, placeOf()); }
        void wakeRow(const I row) { mResting.wake(row, placeOf()); }

    private:
        auto placeOf()
        {
            return [this](const I at) -> RestPlace<I>& { return this->rowAt(at).mRest; };
        }

        RestQueue<I> mResting;

        /// Each slot's tenant (`generationOf`), parallel to the rows.
        std::vector<std::uint32_t> mGenerations;
    };
}
