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

#include <cassert>
#include <cstddef>
#include <cstdint>
#include <utility>

namespace Nav {
SolidBuilder::SolidBuilder(const FieldShape& shape)
    : mShape(shape) {
    assert(shape.getColumnCount() < sNone);
    // Most columns hold one floor or two. More share the same pool, however they are distributed.
    mSpans.reserve(shape.getColumnCount() * 2);
    mSpans.resize(shape.getColumnCount());
}

std::uint32_t SolidBuilder::keep(const Span span) {
    std::uint32_t taken = mFree;
    if (taken == sNone) {
        assert(mSpans.size() < sNone);
        taken = static_cast<std::uint32_t>(mSpans.size());
        mSpans.push_back(span);
    } else {
        mFree = mSpans[taken].mNext;
        mSpans[taken] = span;
    }
    return taken;
}

void SolidBuilder::insert(std::uint32_t at, SolidSpan added, const std::int32_t climb) {
    while (std::cmp_less(mSpans[at].mUpper, added.mLower)) {
        if (mSpans[at].mNext == sNone) {
            const std::uint32_t next = keep(Span(added, sNone));
            mSpans[at].mNext = next;
            ++mCount;
            return;
        }
        at = mSpans[at].mNext;
    }
    if (std::cmp_less(added.mUpper, mSpans[at].mLower)) {
        const std::uint32_t next = keep(mSpans[at]);
        mSpans[at] = Span(added, next);
        ++mCount;
        return;
    }

    Span& here = mSpans[at];
    added.merge(here.mLower, here.mUpper, here.mArea, climb);
    std::uint32_t next = here.mNext;
    while (next != sNone && std::cmp_less_equal(mSpans[next].mLower, added.mUpper)) {
        Span& merged = mSpans[next];
        added.merge(merged.mLower, merged.mUpper, merged.mArea, climb);
        const std::uint32_t taken = next;
        next = merged.mNext;
        merged.mNext = mFree;
        mFree = taken;
        --mCount;
    }
    here = Span(added, next);
}

std::vector<std::int32_t> SolidBuilder::getFloors() const {
    std::vector<std::int32_t> floors;
    floors.reserve(mShape.getColumnCount());
    for (std::size_t i = 0; i < mShape.getColumnCount(); ++i) {
        const Span& first = mSpans[i];
        floors.push_back(first.mUpper == 0 ? -1 : std::int32_t{ first.mLower });
    }
    return floors;
}

SolidField SolidBuilder::finish() && {
    SolidField field;
    field.mShape = mShape;
    field.mColumns.resize(mShape.getColumnCount() + 1);
    field.resizeSpans(mCount);
    std::uint32_t at = 0;
    for (std::size_t column = 0; column < mShape.getColumnCount(); ++column) {
        field.mColumns[column] = at;
        const Span* span = &mSpans[column];
        if (span->mUpper == 0) {
            continue;
        }
        do {
            field.mLower[at] = span->mLower;
            field.mUpper[at] = span->mUpper;
            field.mAreas[at] = span->mArea;
            ++at;
            span = span->mNext == sNone ? nullptr : &mSpans[span->mNext];
        } while (span != nullptr);
    }
    field.mColumns.back() = at;
    assert(at == mCount);
    return field;
}
} // namespace Nav
