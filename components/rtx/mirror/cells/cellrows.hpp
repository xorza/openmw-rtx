#pragma once

#include <algorithm>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <memory>
#include <vector>

#include <osg/Vec2i>

namespace Rtx
{
    /// **The cells a placer holds: rows that never move, found by cell and walked in the cells' order**, the same
    /// walk on every machine. A row is a dozen vectors, and held by value in a sorted set every cell adopted or let
    /// go moved each row past it: at a reach of thirty cells a crossing's row of sixty-one let go was ninety thousand
    /// rows moved on its frame (`docs/research/2026-12-01-ring-retarget.md`). A cell let go leaves its row spare,
    /// with the room its vectors grew, for the next held.
    ///
    /// @tparam Held a row: its `mCell`, and a `reuse()` that empties it and keeps its room.
    template <class Held>
    class CellRows
    {
        template <class Row>
        class Walk
        {
        public:
            using iterator_category = std::forward_iterator_tag;
            using value_type = Row;
            using difference_type = std::ptrdiff_t;
            using pointer = Row*;
            using reference = Row&;

            Walk() = default;
            explicit Walk(Held* const* at)
                : mAt(at)
            {
            }

            Row& operator*() const { return **mAt; }
            Row* operator->() const { return *mAt; }
            Walk& operator++()
            {
                ++mAt;
                return *this;
            }
            Walk operator++(std::int32_t)
            {
                const Walk before = *this;
                ++mAt;
                return before;
            }
            bool operator==(const Walk&) const = default;

        private:
            Held* const* mAt = nullptr;
        };

    public:
        using iterator = Walk<Held>;
        using const_iterator = Walk<const Held>;

        CellRows() = default;
        CellRows(const CellRows&) = delete;
        CellRows& operator=(const CellRows&) = delete;
        ~CellRows() = default;

        /// The rows held, by cell: `x` and then `y`, as `osg::Vec2i` orders.
        iterator begin() { return iterator(mHeld.data()); }
        iterator end() { return iterator(mHeld.data() + mHeld.size()); }
        const_iterator begin() const { return const_iterator(mHeld.data()); }
        const_iterator end() const { return const_iterator(mHeld.data() + mHeld.size()); }

        std::size_t size() const { return mHeld.size(); }

        /// The row held at `cell`, or null.
        Held* find(const osg::Vec2i& cell)
        {
            const auto at = lowerBound(cell);
            return at != mHeld.end() && (*at)->mCell == cell ? *at : nullptr;
        }
        const Held* find(const osg::Vec2i& cell) const
        {
            const auto at = lowerBound(cell);
            return at != mHeld.end() && (*at)->mCell == cell ? *at : nullptr;
        }

        bool contains(const osg::Vec2i& cell) const { return find(cell) != nullptr; }

        /// A row nothing holds, empty and with whatever room its last cell grew, for its holder to fill and then
        /// `hold`: a walk meanwhile does not meet it.
        Held& spare()
        {
            if (mSpare.empty())
            {
                mRows.push_back(std::make_unique<Held>());
                // Room for every row to be held, to be spare and to be leaving at once, so no hold and no letting go
                // reaches the heap but the one that made a row.
                mSpare.reserve(mRows.capacity());
                mHeld.reserve(mRows.capacity());
                mLeaving.reserve(mRows.capacity());
                return *mRows.back();
            }
            Held& row = *mSpare.back();
            mSpare.pop_back();
            return row;
        }

        /// Holds `row`, a `spare()` filled, at its `mCell`, which holds none.
        void hold(Held& row)
        {
            const auto at = lowerBound(row.mCell);
            assert((at == mHeld.end() || (*at)->mCell != row.mCell) && "a cell held twice");
            mHeld.insert(at, &row);
        }

        /// Lets go of every held row `keep` refuses, in the cells' order: `letGo(row)` for what it stands and was
        /// lent, then its `reuse()`, and the row is spare. The rows kept close up first, so `letGo` meets the held as
        /// they will stand.
        /// @return how many went.
        template <class Keep, class LetGo>
        std::size_t letGoUnless(Keep keep, LetGo letGo)
        {
            assert(mLeaving.empty() && "rows let go of while rows are let go of");
            std::size_t kept = 0;
            for (Held* const row : mHeld)
            {
                if (keep(*row))
                    mHeld[kept++] = row;
                else
                    mLeaving.push_back(row);
            }
            mHeld.resize(kept);

            const std::size_t gone = mLeaving.size();
            for (Held* const row : mLeaving)
            {
                letGo(*row);
                row->reuse();
                mSpare.push_back(row);
            }
            mLeaving.clear();
            return gone;
        }

    private:
        /// Where `cell`'s row stands or would. By `osg::Vec2i`'s own order, which states a less-than and no more.
        auto lowerBound(const osg::Vec2i& cell) const
        {
            return std::lower_bound(mHeld.begin(), mHeld.end(), cell,
                [](const Held* const row, const osg::Vec2i& at) { return row->mCell < at; });
        }

        /// Every row ever made, where it stays.
        std::vector<std::unique_ptr<Held>> mRows;

        /// The rows held, by cell, and those nothing holds.
        std::vector<Held*> mHeld;
        std::vector<Held*> mSpare;

        /// The rows `letGoUnless` is letting go of, refilled a call.
        std::vector<Held*> mLeaving;
    };
}
