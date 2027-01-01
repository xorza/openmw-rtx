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

#include "rasterize.hpp"

#include <algorithm>
#include <array>
#include <cassert>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <numbers>
#include <span>
#include <utility>

#include <glm/geometric.hpp>
#include <glm/vec3.hpp>
#include <smmintrin.h>

#include "solidbuilder.hpp"
#include "solidfield.hpp"

namespace Nav {
namespace {
/// The most corners of a triangle cut by the four sides of a column.
constexpr std::size_t sCornersMost = 7;

/// A corner of what lies over a row of columns, whose place across the row no longer matters.
struct RowCorner {
    float mAcross;
    float mHeight;
};

template <class Corner>
struct Cut {
    std::array<Corner, sCornersMost> mCorners{};
    std::size_t mCount = 0;

    void add(const Corner& corner) { mCorners[mCount++] = corner; }
};

/// From the least to the greatest of what it was given.
struct Reach {
    float mLeast = 0.0f;
    float mMost = 0.0f;
    std::size_t mCount = 0;

    void add(const float value) {
        mLeast = mCount == 0 ? value : std::min(mLeast, value);
        mMost = mCount == 0 ? value : std::max(mMost, value);
        ++mCount;
    }
};

/// Which way a polygon is cut next.
float getAlong(const glm::vec3& corner) {
    return corner.z;
}

float getAlong(const RowCorner& corner) {
    return corner.mAcross;
}

glm::vec3 mix(const glm::vec3& a, const glm::vec3& b, const float t) {
    return a + (b - a) * t;
}

RowCorner mix(const RowCorner& a, const RowCorner& b, const float t) {
    return { .mAcross = a.mAcross + (b.mAcross - a.mAcross) * t, .mHeight = a.mHeight + (b.mHeight - a.mHeight) * t };
}

template <class Corner>
Corner crossing(const Corner& a, const Corner& b, const float from, const float to) {
    return mix(a, b, from / (from - to));
}

template <class Corner>
Corner crossing(const Corner& a, const Corner& b, const float line) {
    return crossing(a, b, line - getAlong(a), line - getAlong(b));
}

/// What of a triangle lies over one row.
struct RowPart {
    Cut<RowCorner> mPolygon;
    Reach mAcross;

    void add(const glm::vec3& corner) {
        mPolygon.add({ .mAcross = corner.x, .mHeight = corner.y });
        mAcross.add(corner.x);
    }
};

/// What of it lies over one column, of which only the heights matter.
struct ColumnPart {
    Reach mHeights;

    void add(const RowCorner& corner) { mHeights.add(corner.mHeight); }
};

/// Cuts `polygon` along `line`: what lies before it goes to `near`, the rest to `far`, and a corner on it to both.
template <class Corner, class Part>
void divide(const Cut<Corner>& polygon, const float line, Part& near, Cut<Corner>& far) {
    far.mCount = 0;
    if (polygon.mCount == 0) {
        return;
    }
    const Corner* last = &polygon.mCorners[polygon.mCount - 1];
    float lastBefore = line - getAlong(*last);
    for (std::size_t i = 0; i < polygon.mCount; ++i) {
        const Corner& corner = polygon.mCorners[i];
        const float before = line - getAlong(corner);
        if (before >= 0 && lastBefore >= 0) {
            near.add(corner);
            if (before == 0) {
                far.add(corner);
            }
        } else if (before < 0 && lastBefore < 0) {
            far.add(corner);
        } else {
            const Corner cut = crossing(*last, corner, lastBefore, before);
            near.add(cut);
            far.add(cut);
            // One on the line is the crossing itself.
            if (before > 0) {
                near.add(corner);
            } else if (before < 0) {
                far.add(corner);
            }
        }
        last = &corner;
        lastBefore = before;
    }
}

/// A field's measures as a triangle is held against them.
struct Grid {
    const FieldShape& mShape;
    float mPerSide;
    float mPerHeight;

    SolidBuilder& mInto;
    std::int32_t mClimb;

    Grid(SolidBuilder& into, const std::int32_t climb)
        : mShape(into.getShape())
        , mPerSide(1.0f / mShape.mCellSide)
        , mPerHeight(1.0f / mShape.mCellHeight)
        , mInto(into)
        , mClimb(climb) {}

    float getColumn(const float at) const { return (at - mShape.mLeast.x) * mPerSide; }

    float getRow(const float at) const { return (at - mShape.mLeast.z) * mPerSide; }

    float getColumnBegin(const std::int32_t column) const {
        return mShape.mLeast.x + static_cast<float>(column) * mShape.mCellSide;
    }

    float getRowBegin(const std::int32_t row) const {
        return mShape.mLeast.z + static_cast<float>(row) * mShape.mCellSide;
    }

    // Same sign and within a factor of two makes the subtraction in mix exact (Sterbenz's lemma).
    // Every cut then stays between its endpoints. If both start in one voxel, any part fills that voxel.
    bool isFlat(const float low, const float high) const {
        if (low == high) {
            return true;
        }
        if (high > 2.0f * low && low < 2.0f * high) {
            return false;
        }
        const float bottom = mShape.mLeast.y;
        const float least = low - bottom;
        const float most = high - bottom;
        return least >= 0.0f && most <= mShape.mMost.y - bottom
            && static_cast<std::int32_t>(least * mPerHeight) == static_cast<std::int32_t>(most * mPerHeight);
    }

    enum class Fill { Column, Row };

    template <Fill Mode = Fill::Column>
    void fill(
        const std::int32_t row,
        const std::int32_t begin,
        const std::int32_t end,
        float lowest,
        float highest,
        const std::uint8_t area
    ) const {
        const float bottom = mShape.mLeast.y;
        const float tall = mShape.mMost.y - bottom;
        lowest -= bottom;
        highest -= bottom;
        if (lowest < 0.0f || highest > tall) [[unlikely]] {
            if (highest < 0.0f || lowest > tall) {
                return;
            }
            lowest = std::max(lowest, 0.0f);
            highest = std::min(highest, tall);
        }
        auto lower = static_cast<std::int32_t>(lowest * mPerHeight);
        const auto past = static_cast<std::int32_t>(std::ceil(highest * mPerHeight));
        std::int32_t upper = std::max(past, lower + 1);
        if (upper > SolidField::sHeightMost) [[unlikely]] {
            lower = std::min(lower, SolidField::sHeightMost - 1);
            upper = SolidField::sHeightMost;
        }
        const SolidSpan span{ .mLower = lower, .mUpper = upper, .mArea = area };
        if (Mode == Fill::Row && mInto.tryAddRow(row, begin, end + 1, span)) {
            return;
        }
        for (std::int32_t column = begin; column <= end; ++column) {
            mInto.add(column, row, span, mClimb);
        }
    }
};

glm::vec3 getLeast(const glm::vec3& a, const glm::vec3& b, const glm::vec3& c) {
    return { std::min({ a.x, b.x, c.x }), std::min({ a.y, b.y, c.y }), std::min({ a.z, b.z, c.z }) };
}

glm::vec3 getMost(const glm::vec3& a, const glm::vec3& b, const glm::vec3& c) {
    return { std::max({ a.x, b.x, c.x }), std::max({ a.y, b.y, c.y }), std::max({ a.z, b.z, c.z }) };
}

bool isApart(const glm::vec3& least, const glm::vec3& most, const FieldShape& shape) {
    return least.x > shape.mMost.x || most.x < shape.mLeast.x || least.y > shape.mMost.y || most.y < shape.mLeast.y
        || least.z > shape.mMost.z || most.z < shape.mLeast.z;
}

/// Between two corners each cut meets the same two edges. Keep their direction and cut from the last intersection,
/// since interpolating from the triangle's original ends rounds differently.
struct Strip {
    std::size_t mFirst = 0;
    std::size_t mSecond = 0;
    float mUntil = std::numeric_limits<float>::lowest();
};

template <class Corner>
Strip getStrip(const Cut<Corner>& rest, const float line) {
    std::size_t first = 0;
    std::size_t second = 0;
    std::size_t count = 0;
    float until = std::numeric_limits<float>::max();
    for (std::size_t i = 0; i < rest.mCount; ++i) {
        const float x = getAlong(rest.mCorners[i]);
        if (x < line) {
            first = second;
            second = i;
            ++count;
        } else {
            until = std::min(until, x);
        }
    }
    if (count != 2 || rest.mCount < 3) {
        return {};
    }
    if (first == 0 && second + 1 == rest.mCount) {
        std::swap(first, second);
    } else if (first + 1 != second) {
        return {};
    }
    return { .mFirst = first, .mSecond = second, .mUntil = until };
}

bool takeStrip(const Strip& strip, Cut<glm::vec3>& rest, const float line, RowPart& part) {
    if (line >= strip.mUntil) {
        return false;
    }
    const std::size_t first = strip.mFirst;
    const std::size_t second = strip.mSecond;
    const glm::vec3& a = rest.mCorners[first == 0 ? rest.mCount - 1 : first - 1];
    const glm::vec3& d = rest.mCorners[second + 1 == rest.mCount ? 0 : second + 1];
    glm::vec3& b = rest.mCorners[first];
    glm::vec3& c = rest.mCorners[second];
    if (line <= std::max(b.z, c.z)) {
        return false;
    }
    const glm::vec3 nextB = crossing(a, b, line);
    const glm::vec3 nextC = crossing(c, d, line);
    part.add(nextB);
    part.add(b);
    part.add(c);
    part.add(nextC);
    b = nextB;
    c = nextC;
    return true;
}

std::int32_t addStrip(
    const Grid& grid,
    const std::int32_t row,
    std::int32_t column,
    const std::int32_t end,
    Cut<RowCorner>& rest,
    const std::uint8_t area
) {
    const float side = grid.mShape.mCellSide;
    float line = grid.getColumnBegin(column) + side;
    const auto [first, second, until] = getStrip(rest, line);
    if (line >= until) {
        return column;
    }
    const RowCorner a = rest.mCorners[first == 0 ? rest.mCount - 1 : first - 1];
    const RowCorner d = rest.mCorners[second + 1 == rest.mCount ? 0 : second + 1];
    const RowCorner b = rest.mCorners[first];
    const RowCorner c = rest.mCorners[second];
    // Traverse the two edges in polygon order, a to b and c to d. The last cut feeds the next
    // interpolation so that the rounding at each column agrees with divide.
    const __m128 ends = _mm_setr_ps(a.mAcross, a.mHeight, d.mAcross, d.mHeight);
    __m128 cut = _mm_setr_ps(b.mAcross, b.mHeight, c.mAcross, c.mHeight);
    float priorLow = std::min(b.mHeight, c.mHeight);
    float priorHigh = std::max(b.mHeight, c.mHeight);
    float across = 0.0f;
    // The final column still needs the test against the original extent.
    do {
        const __m128 start = _mm_blend_ps(ends, cut, 12);
        const __m128 finish = _mm_blend_ps(cut, ends, 12);
        const __m128 at = _mm_set1_ps(line);
        const __m128 from = _mm_moveldup_ps(_mm_sub_ps(at, start));
        const __m128 to = _mm_moveldup_ps(_mm_sub_ps(at, finish));
        const __m128 t = _mm_div_ps(from, _mm_sub_ps(from, to));
        cut = _mm_add_ps(start, _mm_mul_ps(_mm_sub_ps(finish, start), t));
        const __m128 right = _mm_movehl_ps(cut, cut);
        const __m128 high = _mm_max_ps(cut, right);
        const __m128 low = _mm_min_ps(cut, right);
        const float nextLow = _mm_cvtss_f32(_mm_movehdup_ps(low));
        const float nextHigh = _mm_cvtss_f32(_mm_movehdup_ps(high));
        across = _mm_cvtss_f32(high);
        const float least = std::min(priorLow, nextLow);
        const float most = std::max(priorHigh, nextHigh);
        priorLow = nextLow;
        priorHigh = nextHigh;
        grid.fill(row, column, column, least, most, area);
        line = grid.getColumnBegin(++column) + side;
    } while (column < end && line < until && line > across);
    std::array<float, 4> corners{};
    _mm_storeu_ps(corners.data(), cut);
    rest.mCorners[first] = { .mAcross = corners[0], .mHeight = corners[1] };
    rest.mCorners[second] = { .mAcross = corners[2], .mHeight = corners[3] };
    return column;
}

/// Strictly inside both ends, every cut of a flat row has two crossings and at least one corner between.
/// Allow for rounding both grid lines and the carried crossing. Each uses at most eight float operations,
/// on differences at most twice the largest coordinate. A crossing must stay short of the next line.
bool spansRow(const Grid& grid, const Reach& reach, const std::int32_t begin, const std::int32_t end) {
    const float side = grid.mShape.mCellSide;
    const float extent = std::max(
        { std::abs(reach.mLeast), std::abs(reach.mMost), std::abs(grid.mShape.mLeast.x),
            static_cast<float>(end) * side }
    );
    return side > 32 * std::numeric_limits<float>::epsilon() * extent
        && reach.mMost > grid.getColumnBegin(end - 1) + side && reach.mLeast < grid.getColumnBegin(begin) + side;
}

void addRow(const Grid& grid, const std::int32_t row, RowPart& ofRow, const bool flat, const std::uint8_t area) {
    const std::int32_t columns = grid.mShape.mAcross;
    const float first = grid.getColumn(ofRow.mAcross.mLeast);
    const float last = grid.getColumn(ofRow.mAcross.mMost);
    if (last <= -1.0f || first >= static_cast<float>(columns)) {
        return;
    }
    // One outside the field for clipping. A distant corner can exceed the range of an integer index.
    const auto begin = static_cast<std::int32_t>(std::max(first, -1.0f));
    const auto end = static_cast<std::int32_t>(std::min(last, static_cast<float>(columns - 1)));

    if (flat && end - begin >= 3 && spansRow(grid, ofRow.mAcross, begin, end)) {
        const float height = ofRow.mPolygon.mCorners[0].mHeight;
        grid.fill<Grid::Fill::Row>(row, std::max(begin, 0), end, height, height, area);
        return;
    }

    Cut<RowCorner> spare;
    Cut<RowCorner>* rest = &ofRow.mPolygon;
    Cut<RowCorner>* left = &spare;
    for (std::int32_t column = begin; column <= end;) {
        const float line = grid.getColumnBegin(column) + grid.mShape.mCellSide;
        ColumnPart part;
        if (column == end && ofRow.mAcross.mMost <= line) {
            for (std::size_t i = 0; i < rest->mCount; ++i) {
                part.add(rest->mCorners[i]);
            }
        } else {
            divide(*rest, line, part, *left);
            std::swap(rest, left);
        }
        const Reach& heights = part.mHeights;
        if (heights.mCount >= 3 && column >= 0) {
            grid.fill(row, column, column, heights.mLeast, heights.mMost, area);
        }
        ++column;
        if (column + 1 < end) {
            column = addStrip(grid, row, column, end, *rest, area);
        }
    }
}

void addTriangle(
    const Grid& grid,
    const glm::vec3& a,
    const glm::vec3& b,
    const glm::vec3& c,
    const std::uint8_t area
) {
    const glm::vec3 least = getLeast(a, b, c);
    const glm::vec3 most = getMost(a, b, c);
    if (isApart(least, most, grid.mShape)) {
        return;
    }
    const auto lastRow = static_cast<float>(grid.mShape.mRows - 1);
    // From one before the first, so that what lies outside the field is cut off.
    const auto begin = static_cast<std::int32_t>(std::clamp(grid.getRow(least.z), -1.0f, lastRow));
    const auto end = static_cast<std::int32_t>(std::clamp(grid.getRow(most.z), 0.0f, lastRow));

    if (const float first = grid.getColumn(least.x); begin == end && begin >= 0 && first >= 0.0f
        && first < static_cast<float>(grid.mShape.mAcross) && std::floor(first) == std::floor(grid.getColumn(most.x))) {
        const auto column = static_cast<std::int32_t>(first);
        const float columnBegin = grid.getColumnBegin(column);
        const float rowBegin = grid.getRowBegin(begin);
        if (least.x >= columnBegin && most.x <= columnBegin + grid.mShape.mCellSide && least.z >= rowBegin
            && most.z <= rowBegin + grid.mShape.mCellSide) {
            grid.fill(begin, column, column, least.y, most.y, area);
            return;
        }
    }

    const bool flat = grid.isFlat(least.y, most.y);
    Cut<glm::vec3> whole;
    whole.add(a);
    whole.add(b);
    whole.add(c);
    Cut<glm::vec3> spare;
    Cut<glm::vec3>* rest = &whole;
    Cut<glm::vec3>* left = &spare;
    Strip strip;
    for (std::int32_t row = begin; row <= end; ++row) {
        const float line = grid.getRowBegin(row) + grid.mShape.mCellSide;
        RowPart part;
        if (row == end && most.z <= line) {
            for (std::size_t i = 0; i < rest->mCount; ++i) {
                part.add(rest->mCorners[i]);
            }
        } else if (row == end || !takeStrip(strip, *rest, line, part)) {
            divide(*rest, line, part, *left);
            std::swap(rest, left);
            if (row + 1 < end) {
                strip = getStrip(*rest, grid.getRowBegin(row + 1) + grid.mShape.mCellSide);
            }
        }
        if (part.mPolygon.mCount >= 3 && row >= 0) {
            addRow(grid, row, part, flat, area);
        }
    }
}
} // namespace

void clearSteep(
    const std::span<const glm::vec3> corners,
    const std::span<const std::int32_t> indices,
    const float slopeMost,
    const std::span<std::uint8_t> areas
) {
    assert(indices.size() == 3 * areas.size());
    const float upLeast = std::cos(slopeMost / 180.0f * std::numbers::pi_v<float>);
    for (std::size_t i = 0; i < areas.size(); ++i) {
        const glm::vec3& a = corners[static_cast<std::size_t>(indices[3 * i])];
        const glm::vec3 toB = corners[static_cast<std::size_t>(indices[3 * i + 1])] - a;
        const glm::vec3 toC = corners[static_cast<std::size_t>(indices[3 * i + 2])] - a;
        const glm::vec3 normal = glm::cross(toB, toC);
        // One without a surface has no slope either, and stays as it is.
        const float up = normal.y * (1.0f / std::sqrt(glm::dot(normal, normal)));
        if (up <= upLeast) {
            areas[i] = 0;
        }
    }
}

void rasterize(const TriangleView& triangles, const std::int32_t climb, SolidBuilder& into) {
    assert(triangles.mIndices.size() == 3 * triangles.mAreas.size());
    const Grid grid(into, climb);
    for (std::size_t i = 0; i < triangles.mAreas.size(); ++i) {
        const auto getCorner = [&](const std::size_t corner) -> const glm::vec3& {
            return triangles.mCorners[static_cast<std::size_t>(triangles.mIndices[3 * i + corner])];
        };
        addTriangle(grid, getCorner(0), getCorner(1), getCorner(2), triangles.mAreas[i]);
    }
}
} // namespace Nav
