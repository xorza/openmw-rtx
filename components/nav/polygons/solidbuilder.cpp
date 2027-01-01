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
#include <limits>

namespace Nav {
void SolidBuilder::reset(const FieldShape& shape) {
    assert(shape.getColumnCount() < std::numeric_limits<std::uint32_t>::max());
    mShape = shape;
    mFree = sNone;
    mCount = 0;
    mSpans.clear();
    // Most columns hold one floor or two. More share the same pool, however they are distributed.
    mSpans.reserve(shape.getColumnCount() * 2);
    mSpans.resize(shape.getColumnCount());
}

bool SolidBuilder::tryAddRow(
    const std::int32_t row,
    const std::int32_t begin,
    const std::int32_t end,
    const SolidSpan& span
) {
    assert(begin >= 0);
    assert(begin < end);
    assert(end <= mShape.mAcross);
    assert(row >= 0);
    assert(row < mShape.mRows);
    assert(span.mLower >= 0);
    assert(span.mUpper > span.mLower);
    assert(span.mUpper <= SolidField::sHeightMost);
    const std::size_t first = mShape.getColumn(begin, row);
    const auto count = static_cast<std::size_t>(end - begin);
    if (mFree != sNone || span.mLower == 0) {
        return false;
    }
    for (std::size_t i = first; i < first + count; ++i) {
        if (mSpans[i].mUpper == 0 || std::int32_t{ mSpans[i].mUpper } >= span.mLower) {
            return false;
        }
    }

    // Every column gets a new top. The previous tops can move together and keep all their links.
    const std::size_t next = mSpans.size();
    assert(next <= std::numeric_limits<std::uint32_t>::max() - count);
    mSpans.resize(next + count);
    Span* const tops = mSpans.data() + first;
    std::copy_n(tops, count, mSpans.data() + next);
    for (std::size_t i = 0; i < count; ++i) {
        tops[i] = Span(span, static_cast<std::uint32_t>(next + i));
    }
    mCount += count;
    return true;
}

SolidBuilder::Floors SolidBuilder::getFloors() const {
    Floors floors;
    floors.mStarts.resize(mShape.getColumnCount());
    if (mSpans.size() == floors.mStarts.size()) {
        floors.mComplete = mCount == mSpans.size();
        for (std::size_t i = 0; i < floors.mStarts.size(); ++i) {
            floors.mStarts[i] = mSpans[i].getFloor();
        }
        return floors;
    }
    floors.mComplete = true;
    for (std::size_t i = 0; i < floors.mStarts.size(); ++i) {
        const Span* first = &mSpans[i];
        while (first->mNext != sNone) {
            first = &mSpans[first->mNext];
        }
        floors.mStarts[i] = first->getFloor();
        floors.mComplete &= first->mUpper != 0;
    }
    return floors;
}

SolidField SolidBuilder::build() const {
    SolidField field;
    field.mShape = mShape;
    field.mColumns.resize(mShape.getColumnCount() + 1);
    field.resizeSpans(mCount);
    auto at = static_cast<std::uint32_t>(mCount);
    field.mColumns.back() = at;
    if (mCount == mShape.getColumnCount() && mCount == mSpans.size()) {
        for (std::size_t i = 0; i < mCount; ++i) {
            field.mColumns[i] = static_cast<std::uint32_t>(i);
            field.mLower[i] = mSpans[i].mLower;
            field.mUpper[i] = mSpans[i].mUpper;
            field.mAreas[i] = mSpans[i].mArea;
        }
        return field;
    }
    const auto* const spans = mSpans.data();
    auto* const lower = field.mLower.data();
    auto* const upper = field.mUpper.data();
    auto* const areas = field.mAreas.data();
    auto* const columns = field.mColumns.data();
    for (std::size_t column = mShape.getColumnCount(); column-- > 0;) {
        const Span* span = &spans[column];
        if (span->mUpper != 0) {
            do {
                --at;
                lower[at] = span->mLower;
                upper[at] = span->mUpper;
                areas[at] = span->mArea;
                span = span->mNext == sNone ? nullptr : &spans[span->mNext];
            } while (span != nullptr);
        }
        columns[column] = at;
    }
    assert(at == 0);
    return field;
}
} // namespace Nav
