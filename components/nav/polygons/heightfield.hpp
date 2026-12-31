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

#include <osg/Vec3f>

namespace Nav {
/// The columns of a field and where they stand. The second axis is up in all of the library, as a tile is stored.
struct FieldShape {
    std::int32_t mAcross = 0;
    std::int32_t mRows = 0;
    osg::Vec3f mLeast;
    osg::Vec3f mMost;
    float mCellSide = 0.0f;
    float mCellHeight = 0.0f;
};

/// The voxels `[mLower, mUpper)` of a column. An area of nought is ground nobody walks.
struct SolidSpan {
    std::int32_t mLower = 0;
    std::int32_t mUpper = 0;
    std::uint8_t mArea = 0;
};

/// Solid spans in columns, each column from the bottom up, no two of a column touching.
class Heightfield {
public:
    /// How high the voxels of a field are counted to.
    static constexpr std::int32_t sHeightMost = (1 << 13) - 1;

    /// The place of a span that is not there.
    static constexpr std::uint32_t sNone = 0xffffffff;

    struct Span {
        std::uint32_t mLower : 13;
        std::uint32_t mUpper : 13;
        std::uint32_t mArea : 6;

        /// The place of the next one up, or `sNone`.
        std::uint32_t mNext;
    };

    explicit Heightfield(const FieldShape& shape);

    const FieldShape& getShape() const { return mShape; }

    std::size_t getColumn(const std::int32_t column, const std::int32_t row) const {
        return static_cast<std::size_t>(row) * static_cast<std::size_t>(mShape.mAcross)
            + static_cast<std::size_t>(column);
    }

    std::size_t getColumnCount() const { return mColumns.size(); }

    /// The place of a column's lowest span, or `sNone`.
    std::uint32_t getFirst(const std::size_t column) const { return mColumns[column]; }

    const Span& getSpan(const std::uint32_t place) const { return mSpans[place]; }

    void setArea(const std::uint32_t place, const std::uint8_t area) { mSpans[place].mArea = area; }

    /// Adds `span`, as one with those it touches. The area is the greatest of those whose tops lie within `climb` of
    /// the whole's.
    void addSpan(std::int32_t column, std::int32_t row, const SolidSpan& span, std::int32_t climb);

    /// Puts the spans of `from`, a field with as many columns, into this one, which is empty, `raised` voxels further
    /// up, and leaves out what is then over the top. As `addSpan` would one by one, but without its walk up each
    /// column: a field's spans are in order and apart already.
    void addSpans(const Heightfield& from, std::int32_t raised);

    bool isEmpty() const { return mSpans.empty(); }

private:
    FieldShape mShape;

    /// Row after row.
    std::vector<std::uint32_t> mColumns;
    std::vector<Span> mSpans;

    /// The first of the spans that are part of another by now, each naming the next.
    std::uint32_t mFree = sNone;
};
} // namespace Nav
