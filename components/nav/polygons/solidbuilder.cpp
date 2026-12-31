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

#include "solidbuilder.hpp"

#include <algorithm>
#include <cassert>
#include <cstddef>
#include <cstdint>

namespace Nav {
SolidBuilder::SolidBuilder(const FieldShape& shape)
    : mShape(shape)
    , mColumns(shape.getColumnCount(), sNone) {}

SolidBuilder::SolidBuilder(const FieldShape& shape, const SolidField& from, const std::int32_t raised)
    : SolidBuilder(shape) {
    assert(raised >= 0);
    assert(from.mShape.mAcross == mShape.mAcross);
    assert(from.mShape.mRows == mShape.mRows);

    // In order and apart already, so none looks for its place in the column.
    mCount = from.getCount();
    mSpans.reserve(mCount);
    for (std::size_t column = 0; column < mColumns.size(); ++column) {
        const std::uint32_t end = from.mColumns[column + 1];
        for (std::uint32_t place = from.mColumns[column]; place < end; ++place) {
            assert(from.mUpper[place] + raised <= SolidField::sHeightMost);
            mSpans.push_back(
                { .mLower = static_cast<std::uint16_t>(from.mLower[place] + raised),
                    .mUpper = static_cast<std::uint16_t>(from.mUpper[place] + raised),
                    .mArea = from.mAreas[place],
                    .mNext = place + 1 < end ? place + 1 : sNone }
            );
        }
        if (from.mColumns[column] < end) {
            mColumns[column] = from.mColumns[column];
        }
    }
}

void SolidBuilder::add(
    const std::int32_t column,
    const std::int32_t row,
    const SolidSpan& span,
    const std::int32_t climb
) {
    assert(span.mLower >= 0);
    assert(span.mLower < span.mUpper);
    assert(span.mUpper <= SolidField::sHeightMost);

    SolidSpan added = span;
    std::uint32_t below = sNone;
    std::uint32_t place = mColumns[mShape.getColumn(column, row)];
    while (place != sNone) {
        Span& other = mSpans[place];
        if (std::int32_t{ other.mLower } > added.mUpper) {
            break;
        }
        const std::uint32_t next = other.mNext;
        if (std::int32_t{ other.mUpper } < added.mLower) {
            below = place;
        } else {
            added.mLower = std::min<std::int32_t>(added.mLower, other.mLower);
            added.mUpper = std::max<std::int32_t>(added.mUpper, other.mUpper);
            if (added.mUpper - other.mUpper <= climb) {
                added.mArea = std::max(added.mArea, other.mArea);
            }
            other.mNext = mFree;
            mFree = place;
            --mCount;
        }
        place = next;
    }
    const Span kept{ .mLower = static_cast<std::uint16_t>(added.mLower),
        .mUpper = static_cast<std::uint16_t>(added.mUpper),
        .mArea = added.mArea,
        .mNext = place };

    std::uint32_t taken = mFree;
    if (taken == sNone) {
        taken = static_cast<std::uint32_t>(mSpans.size());
        mSpans.push_back(kept);
    } else {
        mFree = mSpans[taken].mNext;
        mSpans[taken] = kept;
    }
    ++mCount;
    (below == sNone ? mColumns[mShape.getColumn(column, row)] : mSpans[below].mNext) = taken;
}

std::vector<std::int32_t> SolidBuilder::getFloors() const {
    std::vector<std::int32_t> floors;
    floors.reserve(mColumns.size());
    for (const std::uint32_t first : mColumns) {
        floors.push_back(first == sNone ? -1 : std::int32_t{ mSpans[first].mLower });
    }
    return floors;
}

SolidField SolidBuilder::finish() && {
    SolidField field;
    field.mShape = mShape;
    field.mColumns.resize(mColumns.size() + 1);
    field.mLower.resize(mCount);
    field.mUpper.resize(mCount);
    field.mAreas.resize(mCount);
    std::uint32_t at = 0;
    for (std::size_t column = 0; column < mColumns.size(); ++column) {
        field.mColumns[column] = at;
        for (std::uint32_t place = mColumns[column]; place != sNone; ++at) {
            const Span& span = mSpans[place];
            field.mLower[at] = span.mLower;
            field.mUpper[at] = span.mUpper;
            field.mAreas[at] = span.mArea;
            place = span.mNext;
        }
    }
    field.mColumns.back() = at;
    assert(at == mCount);
    return field;
}
} // namespace Nav
