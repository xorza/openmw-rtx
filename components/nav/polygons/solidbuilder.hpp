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
#include <vector>

#include "solidfield.hpp"

namespace Nav {
/// Makes a field out of spans that come in any order.
class SolidBuilder {
public:
    explicit SolidBuilder(const FieldShape& shape);

    const FieldShape& getShape() const { return mShape; }

    /// Merges touching spans from the bottom up. The order matters to the area of a joined span.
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

    /// The lower end of each column's lowest span, less than nought for a column of none.
    std::vector<std::int32_t> getFloors() const;

    SolidField finish() &&;

private:
    /// The place of a span that is not there.
    static constexpr std::uint32_t sNone = 0xffffffff;

    struct Span {
        std::uint16_t mLower = 0;
        std::uint16_t mUpper = 0;
        std::uint8_t mArea = 0;

        /// The place of the next one up, or `sNone`.
        std::uint32_t mNext = sNone;

        Span() = default;

        Span(const SolidSpan& span, const std::uint32_t next)
            : mLower(static_cast<std::uint16_t>(span.mLower))
            , mUpper(static_cast<std::uint16_t>(span.mUpper))
            , mArea(span.mArea)
            , mNext(next) {}
    };

    FieldShape mShape;

    /// First, the lowest span of each column, with an upper end of zero if empty. Then all higher spans.
    std::vector<Span> mSpans;

    /// The first of the places no span is at any more, each of which names the next.
    std::uint32_t mFree = sNone;

    std::size_t mCount = 0;

    void insert(std::uint32_t at, SolidSpan added, std::int32_t climb);
    std::uint32_t keep(Span span);
};
} // namespace Nav
