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
#include <numbers>
#include <span>
#include <utility>

#include <osg/Vec3f>

#include "heightfield.hpp"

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
float getAlong(const osg::Vec3f& corner) {
    return corner.z();
}

float getAlong(const RowCorner& corner) {
    return corner.mAcross;
}

osg::Vec3f mix(const osg::Vec3f& a, const osg::Vec3f& b, const float t) {
    return a + (b - a) * t;
}

RowCorner mix(const RowCorner& a, const RowCorner& b, const float t) {
    return { .mAcross = a.mAcross + (b.mAcross - a.mAcross) * t, .mHeight = a.mHeight + (b.mHeight - a.mHeight) * t };
}

/// What of a triangle lies over one row.
struct RowPart {
    Cut<RowCorner> mPolygon;
    Reach mAcross;

    void add(const osg::Vec3f& corner) {
        mPolygon.add({ .mAcross = corner.x(), .mHeight = corner.y() });
        mAcross.add(corner.x());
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

    explicit Grid(const FieldShape& shape)
        : mShape(shape)
        , mPerSide(1.0f / shape.mCellSide)
        , mPerHeight(1.0f / shape.mCellHeight) {}

    std::int32_t getColumn(const float at) const {
        return static_cast<std::int32_t>((at - mShape.mLeast.x()) * mPerSide);
    }

    std::int32_t getRow(const float at) const { return static_cast<std::int32_t>((at - mShape.mLeast.z()) * mPerSide); }

    float getColumnBegin(const std::int32_t column) const {
        return mShape.mLeast.x() + static_cast<float>(column) * mShape.mCellSide;
    }

    float getRowBegin(const std::int32_t row) const {
        return mShape.mLeast.z() + static_cast<float>(row) * mShape.mCellSide;
    }
};

/// Adds what of a triangle lies over one column, from its lowest to its highest, on the voxels it touches.
void addColumn(
    const Grid& grid,
    const std::int32_t column,
    const std::int32_t row,
    float lowest,
    float highest,
    const std::uint8_t area,
    const std::int32_t climb,
    Heightfield& into
) {
    const float bottom = grid.mShape.mLeast.y();
    const float tall = grid.mShape.mMost.y() - bottom;
    lowest -= bottom;
    highest -= bottom;
    if (highest < 0.0f || lowest > tall) {
        return;
    }
    const float first = std::max(lowest, 0.0f) * grid.mPerHeight;
    const float last = std::min(highest, tall) * grid.mPerHeight;
    const std::int32_t lower = std::clamp(static_cast<std::int32_t>(first), 0, Heightfield::sHeightMost);
    if (lower == Heightfield::sHeightMost) {
        // No voxel is left above it.
        return;
    }
    const auto whole = static_cast<std::int32_t>(last);
    const std::int32_t past = whole + (static_cast<float>(whole) < last ? 1 : 0);
    const std::int32_t upper = std::clamp(past, lower + 1, Heightfield::sHeightMost);
    into.addSpan(column, row, { .mLower = lower, .mUpper = upper, .mArea = area }, climb);
}

osg::Vec3f getLeast(const osg::Vec3f& a, const osg::Vec3f& b, const osg::Vec3f& c) {
    return { std::min({ a.x(), b.x(), c.x() }), std::min({ a.y(), b.y(), c.y() }), std::min({ a.z(), b.z(), c.z() }) };
}

osg::Vec3f getMost(const osg::Vec3f& a, const osg::Vec3f& b, const osg::Vec3f& c) {
    return { std::max({ a.x(), b.x(), c.x() }), std::max({ a.y(), b.y(), c.y() }), std::max({ a.z(), b.z(), c.z() }) };
}

bool isApart(const osg::Vec3f& least, const osg::Vec3f& most, const FieldShape& shape) {
    return least.x() > shape.mMost.x() || most.x() < shape.mLeast.x() || least.y() > shape.mMost.y()
        || most.y() < shape.mLeast.y() || least.z() > shape.mMost.z() || most.z() < shape.mLeast.z();
}

/// Adds what of a triangle lies over the row `row`.
void addRow(
    const Grid& grid,
    const std::int32_t row,
    RowPart& ofRow,
    const std::uint8_t area,
    const std::int32_t climb,
    Heightfield& into
) {
    const std::int32_t columns = grid.mShape.mAcross;
    const std::int32_t firstColumn = grid.getColumn(ofRow.mAcross.mLeast);
    const std::int32_t lastColumn = grid.getColumn(ofRow.mAcross.mMost);
    if (lastColumn < 0 || firstColumn >= columns) {
        return;
    }
    // From one before the first, so that what lies outside the field is cut off.
    const std::int32_t begin = std::clamp(firstColumn, -1, columns - 1);
    const std::int32_t end = std::clamp(lastColumn, 0, columns - 1);

    Cut<RowCorner> spare;
    Cut<RowCorner>* rest = &ofRow.mPolygon;
    Cut<RowCorner>* left = &spare;
    for (std::int32_t column = begin; column <= end; ++column) {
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
            addColumn(grid, column, row, heights.mLeast, heights.mMost, area, climb, into);
        }
    }
}

void addTriangle(
    const Grid& grid,
    const osg::Vec3f& a,
    const osg::Vec3f& b,
    const osg::Vec3f& c,
    const std::uint8_t area,
    const std::int32_t climb,
    Heightfield& into
) {
    const osg::Vec3f least = getLeast(a, b, c);
    const osg::Vec3f most = getMost(a, b, c);
    if (isApart(least, most, grid.mShape)) {
        return;
    }
    const std::int32_t rows = grid.mShape.mRows;
    // From one before the first, so that what lies outside the field is cut off.
    const std::int32_t begin = std::clamp(grid.getRow(least.z()), -1, rows - 1);
    const std::int32_t end = std::clamp(grid.getRow(most.z()), 0, rows - 1);

    // Most of a tile's triangles lie in one column, and are cut nowhere.
    if (const std::int32_t column = grid.getColumn(least.x()); begin == end && begin >= 0
        && column == grid.getColumn(most.x()) && column >= 0 && column < grid.mShape.mAcross) {
        const float columnBegin = grid.getColumnBegin(column);
        const float rowBegin = grid.getRowBegin(begin);
        if (least.x() >= columnBegin && most.x() <= columnBegin + grid.mShape.mCellSide && least.z() >= rowBegin
            && most.z() <= rowBegin + grid.mShape.mCellSide) {
            addColumn(grid, column, begin, least.y(), most.y(), area, climb, into);
            return;
        }
    }

    Cut<osg::Vec3f> whole;
    whole.add(a);
    whole.add(b);
    whole.add(c);
    Cut<osg::Vec3f> spare;
    Cut<osg::Vec3f>* rest = &whole;
    Cut<osg::Vec3f>* left = &spare;
    for (std::int32_t row = begin; row <= end; ++row) {
        const float line = grid.getRowBegin(row) + grid.mShape.mCellSide;
        RowPart part;
        if (row == end && most.z() <= line) {
            for (std::size_t i = 0; i < rest->mCount; ++i) {
                part.add(rest->mCorners[i]);
            }
        } else {
            divide(*rest, line, part, *left);
            std::swap(rest, left);
        }
        if (part.mPolygon.mCount >= 3 && row >= 0) {
            addRow(grid, row, part, area, climb, into);
        }
    }
}
} // namespace

void clearSteep(
    const std::span<const osg::Vec3f> corners,
    const std::span<const std::int32_t> indices,
    const float slopeMost,
    const std::span<std::uint8_t> areas
) {
    assert(indices.size() == 3 * areas.size());
    const float upLeast = std::cos(slopeMost / 180.0f * std::numbers::pi_v<float>);
    for (std::size_t i = 0; i < areas.size(); ++i) {
        const osg::Vec3f& a = corners[static_cast<std::size_t>(indices[3 * i])];
        const osg::Vec3f toB = corners[static_cast<std::size_t>(indices[3 * i + 1])] - a;
        const osg::Vec3f toC = corners[static_cast<std::size_t>(indices[3 * i + 2])] - a;
        const osg::Vec3f normal = toB ^ toC;
        // One without a surface has no slope either, and stays as it is.
        const float up = normal.y() * (1.0f / std::sqrt(normal * normal));
        if (up <= upLeast) {
            areas[i] = 0;
        }
    }
}

void rasterize(const TriangleView& triangles, const std::int32_t climb, Heightfield& into) {
    assert(triangles.mIndices.size() == 3 * triangles.mAreas.size());
    const Grid grid(into.getShape());
    for (std::size_t i = 0; i < triangles.mAreas.size(); ++i) {
        const auto getCorner = [&](const std::size_t corner) -> const osg::Vec3f& {
            return triangles.mCorners[static_cast<std::size_t>(triangles.mIndices[3 * i + corner])];
        };
        addTriangle(grid, getCorner(0), getCorner(1), getCorner(2), triangles.mAreas[i], climb, into);
    }
}
} // namespace Nav
