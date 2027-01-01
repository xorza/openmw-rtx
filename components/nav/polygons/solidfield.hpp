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

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <vector>

#include <glm/vec3.hpp>

#include <components/common/bytes/bytebuffer.hpp>

namespace Nav {
/// The columns of a field and where they stand. The second axis is up in all of the library, as a tile is stored.
struct FieldShape {
    std::int32_t mAcross = 0;
    std::int32_t mRows = 0;

    /// How many of the columns on each side belong to the tiles beside this one.
    std::int32_t mBorder = 0;
    glm::vec3 mLeast;
    glm::vec3 mMost;
    float mCellSide = 0.0f;
    float mCellHeight = 0.0f;

    std::size_t getColumn(const std::int32_t column, const std::int32_t row) const {
        return static_cast<std::size_t>(row) * static_cast<std::size_t>(mAcross) + static_cast<std::size_t>(column);
    }

    std::size_t getColumnCount() const { return static_cast<std::size_t>(mAcross) * static_cast<std::size_t>(mRows); }
};

/// The voxels `[mLower, mUpper)` of a column. An area of nought is ground nobody walks.
struct SolidSpan {
    std::int32_t mLower = 0;
    std::int32_t mUpper = 0;
    std::uint8_t mArea = 0;

    void merge(
        const std::uint16_t lower,
        const std::uint16_t upper,
        const std::uint8_t area,
        const std::int32_t climb
    ) {
        mLower = std::min<std::int32_t>(mLower, lower);
        mUpper = std::max<std::int32_t>(mUpper, upper);
        if (mUpper - upper <= climb) {
            mArea = std::max(mArea, area);
        }
    }
};

/// Solid spans, each column's side by side from the bottom up, no two of a column touching: what `SolidBuilder` makes.
struct SolidField {
    /// How high the voxels of a field are counted to: one short of sixteen bits, whose last says "no height"
    /// (`HeightPatch`).
    static constexpr std::int32_t sHeightMost = (1 << 16) - 2;

    FieldShape mShape;

    /// The first span of each column, and one past the last of them all.
    std::vector<std::uint32_t, DefaultInitAllocator<std::uint32_t>> mColumns;

    /// The voxels `[mLower, mUpper)` of each.
    std::vector<std::uint16_t, DefaultInitAllocator<std::uint16_t>> mLower;
    std::vector<std::uint16_t, DefaultInitAllocator<std::uint16_t>> mUpper;

    /// Nought is ground nobody walks.
    std::vector<std::uint8_t, DefaultInitAllocator<std::uint8_t>> mAreas;

    std::size_t getCount() const { return mAreas.size(); }

    void resizeSpans(const std::size_t count) {
        mLower.resize(count);
        mUpper.resize(count);
        mAreas.resize(count);
    }
};
} // namespace Nav
