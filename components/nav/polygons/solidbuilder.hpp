// Copyright (c) 2009-2010 Mikko Mononen memon@inside.org
//
// This software is provided 'as-is', without any express or implied
// warranty.  In no event will the authors be held liable for any damages
// arising from the use of this software.
// Permission is granted to anyone to use this software for any purpose,
// including commercial applications, and to alter it and redistribute it
// freely, subject to the following restrictions:
// 1. The origin of this software must not be misrepresented; you must not
//    claim that you wrote the original software. If you use this software
//    in a product, an acknowledgment in the product documentation would be
//    appreciated but is not required.
// 2. Altered source versions must be plainly marked as such, and must not be
//    misrepresented as being the original software.
// 3. This notice may not be removed or altered from any source distribution.
//
// This is an altered version of Recast (github.com/recastnavigation/recastnavigation), and not the original.

#pragma once

#include <cassert>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <utility>
#include <vector>

#include "solidfield.hpp"

namespace Nav {
/// Makes a field out of spans that come in any order.
class SolidBuilder {
public:
    explicit SolidBuilder(const FieldShape& shape = {}) { reset(shape); }

    void reset(const FieldShape& shape);

    const FieldShape& getShape() const { return mShape; }

    /// Merges touching spans with the area a bottom-up scan would give them.
    void add(const std::int32_t column, const std::int32_t row, const SolidSpan& span, const std::int32_t climb) {
        assert(span.mLower >= 0);
        assert(span.mLower < span.mUpper);
        assert(span.mUpper <= SolidField::sHeightMost);
        const auto at = static_cast<std::uint32_t>(mShape.getColumn(column, row));
        Span& first = mSpans[at];
        if (first.mUpper == 0) {
            first = Span(span, sNone);
            ++mCount;
            return;
        }
        insert(at, span, climb);
    }

    /// Adds a span above columns [begin, end) if their tops can move together. Leaves them alone otherwise.
    bool tryAddRow(std::int32_t row, std::int32_t begin, std::int32_t end, const SolidSpan& span);

    struct Floors {
        /// One plus the lowest occupied voxel in each column, or zero for an empty column.
        std::vector<std::uint16_t> mStarts;
        bool mComplete = false;
    };

    Floors getFloors() const;

    SolidField build() const;

private:
    // Links point into the pool past the columns, so a zero-filled column has no link.
    static constexpr std::uint32_t sNone = 0;

    struct Span {
        std::uint16_t mLower = 0;
        std::uint16_t mUpper = 0;
        std::uint8_t mArea = 0;

        /// The next span down, or `sNone`.
        std::uint32_t mNext = sNone;

        Span() = default;

        Span(const SolidSpan& span, const std::uint32_t next)
            : mLower(static_cast<std::uint16_t>(span.mLower))
            , mUpper(static_cast<std::uint16_t>(span.mUpper))
            , mArea(span.mArea)
            , mNext(next) {}

        std::uint16_t getFloor() const { return static_cast<std::uint16_t>(mLower + (mUpper != 0)); }
    };

    FieldShape mShape;

    /// The top span of each column, with an upper end of zero if empty, then the pool of lower spans.
    std::vector<Span> mSpans;

    /// The first of the places no span is at any more, each of which names the next.
    std::uint32_t mFree = sNone;

    std::size_t mCount = 0;

    void insert(std::uint32_t at, SolidSpan added, const std::int32_t climb) {
        while (std::cmp_less(added.mUpper, mSpans[at].mLower)) {
            if (mSpans[at].mNext == sNone) {
                const std::uint32_t next = keep(Span(added, sNone));
                mSpans[at].mNext = next;
                ++mCount;
                return;
            }
            at = mSpans[at].mNext;
        }
        if (std::cmp_less(mSpans[at].mUpper, added.mLower)) {
            const std::uint32_t next = keep(mSpans[at]);
            mSpans[at] = Span(added, next);
            ++mCount;
            return;
        }

        Span& here = mSpans[at];
        // Only the highest span touched can raise the top. Merge it last so every lower span's area
        // is tested against the original top, just as in bottom-up order.
        std::uint32_t next = here.mNext;
        while (next != sNone && std::cmp_greater_equal(mSpans[next].mUpper, added.mLower)) {
            Span& merged = mSpans[next];
            added.merge(merged.mLower, merged.mUpper, merged.mArea, climb);
            const std::uint32_t taken = next;
            next = merged.mNext;
            merged.mNext = mFree;
            mFree = taken;
            --mCount;
        }
        added.merge(here.mLower, here.mUpper, here.mArea, climb);
        here = Span(added, next);
    }

    std::uint32_t keep(const Span span) {
        std::uint32_t taken = mFree;
        if (taken == sNone) {
            assert(mSpans.size() < std::numeric_limits<std::uint32_t>::max());
            taken = static_cast<std::uint32_t>(mSpans.size());
            mSpans.push_back(span);
        } else {
            mFree = mSpans[taken].mNext;
            mSpans[taken] = span;
        }
        return taken;
    }
};
} // namespace Nav
