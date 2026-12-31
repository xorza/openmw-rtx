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

#include <cstddef>
#include <cstdint>
#include <vector>

#include "solidfield.hpp"

namespace Nav {
/// The voxels `[mLower, mUpper)` of a column. An area of nought is ground nobody walks.
struct SolidSpan {
    std::int32_t mLower = 0;
    std::int32_t mUpper = 0;
    std::uint8_t mArea = 0;
};

/// Makes a field out of spans that come in any order.
class SolidBuilder {
public:
    explicit SolidBuilder(const FieldShape& shape);

    /// With the spans of `from`, a field of as many columns as `shape` has, `raised` voxels further up.
    SolidBuilder(const FieldShape& shape, const SolidField& from, std::int32_t raised);

    const FieldShape& getShape() const { return mShape; }

    /// Adds `span`, as one with those it touches. The area is the greatest of those whose tops lie within `climb` of
    /// the whole's.
    void add(std::int32_t column, std::int32_t row, const SolidSpan& span, std::int32_t climb);

    /// The lower end of each column's lowest span, less than nought for a column of none.
    std::vector<std::int32_t> getFloors() const;

    SolidField finish() &&;

private:
    /// The place of a span that is not there.
    static constexpr std::uint32_t sNone = 0xffffffff;

    struct Span {
        std::uint16_t mLower;
        std::uint16_t mUpper;
        std::uint8_t mArea;

        /// The place of the next one up, or `sNone`.
        std::uint32_t mNext;
    };

    FieldShape mShape;

    /// The place of each column's lowest span, or `sNone`.
    std::vector<std::uint32_t> mColumns;
    std::vector<Span> mSpans;

    /// The first of the places no span is at any more, each of which names the next.
    std::uint32_t mFree = sNone;

    std::size_t mCount = 0;
};
} // namespace Nav
