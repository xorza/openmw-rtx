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

#include "heightfield.hpp"

#include <algorithm>
#include <cassert>
#include <cstddef>
#include <cstdint>

namespace Nav {
Heightfield::Heightfield(const FieldShape& shape)
    : mShape(shape)
    , mColumns(static_cast<std::size_t>(shape.mAcross) * static_cast<std::size_t>(shape.mRows), sNone) {}

void Heightfield::addSpan(
    const std::int32_t column,
    const std::int32_t row,
    const SolidSpan& span,
    const std::int32_t climb
) {
    assert(span.mLower >= 0);
    assert(span.mLower < span.mUpper);
    assert(span.mUpper <= sHeightMost);

    Span added{ .mLower = static_cast<std::uint32_t>(span.mLower),
        .mUpper = static_cast<std::uint32_t>(span.mUpper),
        .mArea = span.mArea,
        .mNext = sNone };
    std::uint32_t below = sNone;
    std::uint32_t place = mColumns[getColumn(column, row)];
    while (place != sNone) {
        Span& other = mSpans[place];
        if (other.mLower > added.mUpper) {
            break;
        }
        const std::uint32_t next = other.mNext;
        if (other.mUpper < added.mLower) {
            below = place;
        } else {
            added.mLower = std::min<std::uint32_t>(added.mLower, other.mLower);
            added.mUpper = std::max<std::uint32_t>(added.mUpper, other.mUpper);
            if (static_cast<std::int32_t>(added.mUpper - other.mUpper) <= climb) {
                added.mArea = std::max<std::uint32_t>(added.mArea, other.mArea);
            }
            other.mNext = mFree;
            mFree = place;
        }
        place = next;
    }
    added.mNext = place;

    std::uint32_t taken = mFree;
    if (taken == sNone) {
        taken = static_cast<std::uint32_t>(mSpans.size());
        mSpans.push_back(added);
    } else {
        mFree = mSpans[taken].mNext;
        mSpans[taken] = added;
    }
    (below == sNone ? mColumns[getColumn(column, row)] : mSpans[below].mNext) = taken;
}

void Heightfield::addSpans(const Heightfield& from, const std::int32_t raised) {
    assert(raised >= 0);
    assert(isEmpty());
    assert(from.mShape.mAcross == mShape.mAcross);
    assert(from.mShape.mRows == mShape.mRows);

    mSpans.reserve(from.mSpans.size());
    for (std::size_t column = 0; column < mColumns.size(); ++column) {
        std::uint32_t below = sNone;
        for (std::uint32_t place = from.mColumns[column]; place != sNone; place = from.mSpans[place].mNext) {
            const Span& span = from.mSpans[place];
            const std::int32_t lower = static_cast<std::int32_t>(span.mLower) + raised;
            const std::int32_t upper = std::min(static_cast<std::int32_t>(span.mUpper) + raised, sHeightMost);
            if (lower >= upper) {
                break;
            }
            const auto taken = static_cast<std::uint32_t>(mSpans.size());
            mSpans.push_back(
                { .mLower = static_cast<std::uint32_t>(lower),
                    .mUpper = static_cast<std::uint32_t>(upper),
                    .mArea = span.mArea,
                    .mNext = sNone }
            );
            (below == sNone ? mColumns[column] : mSpans[below].mNext) = taken;
            below = taken;
        }
    }
}
} // namespace Nav
