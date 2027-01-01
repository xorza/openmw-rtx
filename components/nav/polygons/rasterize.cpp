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
        if ((before >= 0) != (lastBefore >= 0)) {
            const Corner crossing = mix(*last, corner, lastBefore / (lastBefore - before));
            near.add(crossing);
            far.add(crossing);
            // One on the line is the crossing itself.
            if (before > 0) {
                near.add(corner);
            } else if (before < 0) {
                far.add(corner);
            }
        } else {
            if (before >= 0) {
                near.add(corner);
            }
            if (before <= 0) {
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

    std::int32_t getColumn(const float at) const {
        return static_cast<std::int32_t>((at - mShape.mLeast.x) * mPerSide);
    }

    std::int32_t getRow(const float at) const { return static_cast<std::int32_t>((at - mShape.mLeast.z) * mPerSide); }

    float getColumnBegin(const std::int32_t column) const {
        return mShape.mLeast.x + static_cast<float>(column) * mShape.mCellSide;
    }

    float getRowBegin(const std::int32_t row) const {
        return mShape.mLeast.z + static_cast<float>(row) * mShape.mCellSide;
    }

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
        if (highest < 0.0f || lowest > tall) {
            return;
        }
        const float first = std::max(lowest, 0.0f) * mPerHeight;
        const float last = std::min(highest, tall) * mPerHeight;
        // Held to what is counted, as a float rounds.
        const std::int32_t lower = std::min(static_cast<std::int32_t>(first), SolidField::sHeightMost - 1);
        const auto past = static_cast<std::int32_t>(std::ceil(last));
        const std::int32_t upper = std::clamp(past, lower + 1, SolidField::sHeightMost);
        const SolidSpan span{ .mLower = lower, .mUpper = upper, .mArea = area };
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
    std::size_t first = 0;
    std::size_t second = 0;
    std::size_t count = 0;
    float until = std::numeric_limits<float>::max();
    for (std::size_t i = 0; i < rest.mCount; ++i) {
        const float x = rest.mCorners[i].mAcross;
        if (x < line) {
            first = second;
            second = i;
            ++count;
        } else {
            until = std::min(until, x);
        }
    }
    if (count != 2 || rest.mCount < 3) {
        return column;
    }
    if (first == 0 && second + 1 == rest.mCount) {
        std::swap(first, second);
    } else if (first + 1 != second) {
        return column;
    }
    const RowCorner a = rest.mCorners[first == 0 ? rest.mCount - 1 : first - 1];
    const RowCorner d = rest.mCorners[second + 1 == rest.mCount ? 0 : second + 1];
    RowCorner b = rest.mCorners[first];
    RowCorner c = rest.mCorners[second];
    // Leave the final column to the row. Its original extent decides whether a cut is needed.
    while (column < end && line < until && line > std::max(b.mAcross, c.mAcross)) {
        const float beforeA = line - a.mAcross;
        const float beforeC = line - c.mAcross;
        const RowCorner nextB = mix(a, b, beforeA / (beforeA - (line - b.mAcross)));
        const RowCorner nextC = mix(c, d, beforeC / (beforeC - (line - d.mAcross)));
        const float least = std::min({ b.mHeight, c.mHeight, nextB.mHeight, nextC.mHeight });
        const float most = std::max({ b.mHeight, c.mHeight, nextB.mHeight, nextC.mHeight });
        grid.fill(row, column, column, least, most, area);
        b = nextB;
        c = nextC;
        line = grid.getColumnBegin(++column) + side;
    }
    rest.mCorners[first] = b;
    rest.mCorners[second] = c;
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
    const std::int32_t firstColumn = grid.getColumn(ofRow.mAcross.mLeast);
    const std::int32_t lastColumn = grid.getColumn(ofRow.mAcross.mMost);
    if (lastColumn < 0 || firstColumn >= columns) {
        return;
    }
    // From one before the first, so that what lies outside the field is cut off.
    const std::int32_t begin = std::clamp(firstColumn, -1, columns - 1);
    const std::int32_t end = std::clamp(lastColumn, 0, columns - 1);

    if (flat && end - begin >= 3 && spansRow(grid, ofRow.mAcross, begin, end)) {
        const float height = ofRow.mPolygon.mCorners[0].mHeight;
        grid.fill(row, std::max(begin, 0), end, height, height, area);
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
    const std::int32_t rows = grid.mShape.mRows;
    // From one before the first, so that what lies outside the field is cut off.
    const std::int32_t begin = std::clamp(grid.getRow(least.z), -1, rows - 1);
    const std::int32_t end = std::clamp(grid.getRow(most.z), 0, rows - 1);

    // Most of a tile's triangles lie in one column, and are cut nowhere.
    if (const std::int32_t column = grid.getColumn(least.x);
        begin == end && begin >= 0 && column == grid.getColumn(most.x) && column >= 0 && column < grid.mShape.mAcross) {
        const float columnBegin = grid.getColumnBegin(column);
        const float rowBegin = grid.getRowBegin(begin);
        if (least.x >= columnBegin && most.x <= columnBegin + grid.mShape.mCellSide && least.z >= rowBegin
            && most.z <= rowBegin + grid.mShape.mCellSide) {
            grid.fill(begin, column, column, least.y, most.y, area);
            return;
        }
    }

    Cut<glm::vec3> whole;
    whole.add(a);
    whole.add(b);
    whole.add(c);
    Cut<glm::vec3> spare;
    Cut<glm::vec3>* rest = &whole;
    Cut<glm::vec3>* left = &spare;
    for (std::int32_t row = begin; row <= end; ++row) {
        const float line = grid.getRowBegin(row) + grid.mShape.mCellSide;
        RowPart part;
        if (row == end && most.z <= line) {
            for (std::size_t i = 0; i < rest->mCount; ++i) {
                part.add(rest->mCorners[i]);
            }
        } else {
            divide(*rest, line, part, *left);
            std::swap(rest, left);
        }
        if (part.mPolygon.mCount >= 3 && row >= 0) {
            addRow(grid, row, part, least.y == most.y, area);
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
