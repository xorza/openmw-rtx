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
#include <limits>

namespace Nav {
SolidBuilder::SolidBuilder(const FieldShape& shape)
    : mShape(shape) {
    assert(shape.getColumnCount() < std::numeric_limits<std::uint32_t>::max());
    // Most columns hold one floor or two. More share the same pool, however they are distributed.
    mSpans.reserve(shape.getColumnCount() * 2);
    mSpans.resize(shape.getColumnCount());
}

std::vector<std::int32_t> SolidBuilder::getFloors() const {
    std::vector<std::int32_t> floors(mShape.getColumnCount());
    if (mSpans.size() == floors.size()) {
        for (std::size_t i = 0; i < floors.size(); ++i) {
            floors[i] = mSpans[i].mUpper == 0 ? -1 : std::int32_t{ mSpans[i].mLower };
        }
        return floors;
    }
    for (std::size_t i = 0; i < floors.size(); ++i) {
        const Span* first = &mSpans[i];
        while (first->mNext != sNone) {
            first = &mSpans[first->mNext];
        }
        floors[i] = first->mUpper == 0 ? -1 : std::int32_t{ first->mLower };
    }
    return floors;
}

SolidField SolidBuilder::finish() && {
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
