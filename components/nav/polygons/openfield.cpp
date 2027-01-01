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

#include "openfield.hpp"

#include <algorithm>
#include <array>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <span>
#include <utility>
#include <vector>

#include <glm/vec3.hpp>

#include "contours.hpp"
#include "directions.hpp"
#include "fulllayers.hpp"
#include "solidfield.hpp"

namespace Nav {
namespace {
/// Over a column's last span: further up than any walker is tall.
constexpr std::int32_t sSky = std::numeric_limits<std::int32_t>::max() / 2;

std::int32_t getCeiling(const SolidField& solid, const std::uint32_t place, const std::uint32_t columnEnd) {
    return place + 1 == columnEnd ? sSky : std::int32_t{ solid.mLower[place + 1] };
}

/// The area of the span at `place`. **A low obstacle is walked as what is under it**, of which the next one up takes no
/// more: it looks at the field as it was filled.
std::uint8_t getWalkedArea(
    const SolidField& solid,
    const std::uint32_t place,
    const std::uint32_t columnBegin,
    const std::int32_t climb
) {
    const bool isOver = solid.mAreas[place] == 0 && place != columnBegin && solid.mAreas[place - 1] != 0
        && solid.mUpper[place] - solid.mUpper[place - 1] <= climb;
    return solid.mAreas[isOver ? place - 1 : place];
}

struct Side {
    std::uint32_t mBegin;
    std::uint32_t mEnd;
};

using Sides = std::array<Side, sDirections>;

Sides getSides(const std::vector<std::uint32_t>& columns, const std::size_t here, const std::size_t across) {
    const auto at = [&](const std::size_t there) { return Side{ columns[there], columns[there + 1] }; };
    return { at(here - 1), at(here + across), at(here + 1), at(here - across) };
}

/// Each floor stands higher than the one before. Once the ceiling to the side is too low, no later floor
/// can step or fall through that gap either.
bool isLedge(
    const SolidField& solid,
    Sides& sides,
    const std::int32_t floor,
    const std::int32_t ceiling,
    const WalkerShape& walker
) {
    // Stepping through needs at least the walker's height. A ledge needs strictly more.
    if (ceiling - floor == walker.mHeight) {
        return false;
    }
    std::int32_t lowest = floor;
    std::int32_t highest = floor;
    for (Side& side : sides) {
        const std::uint32_t end = side.mEnd;
        if (side.mBegin == end || solid.mLower[side.mBegin] - floor > walker.mHeight) {
            return true;
        }
        while (side.mBegin + 1 < end && solid.mLower[side.mBegin + 1] - floor <= walker.mHeight) {
            ++side.mBegin;
        }
        for (std::uint32_t place = side.mBegin; place < end; ++place) {
            const std::int32_t beside = solid.mUpper[place];
            const std::int32_t step = beside - floor;
            if (step > walker.mClimb || ceiling - beside <= walker.mHeight) {
                break;
            }
            if (getCeiling(solid, place, end) - beside <= walker.mHeight) {
                continue;
            }
            if (step < -walker.mClimb) {
                return true;
            }
            lowest = std::min(lowest, beside);
            highest = std::max(highest, beside);
        }
    }
    return highest - lowest > walker.mClimb;
}

FieldShape getOpenShape(const SolidField& solid, const WalkerShape& walker) {
    const std::int32_t left = solid.mShape.mBorder - walker.mBorder;
    assert(left >= 0);
    FieldShape shape = solid.mShape;
    shape.mAcross -= 2 * left;
    shape.mRows -= 2 * left;
    shape.mBorder = walker.mBorder;
    const float leftSide = static_cast<float>(left) * shape.mCellSide;
    shape.mLeast += glm::vec3(leftSide, 0, leftSide);
    shape.mMost += glm::vec3(-leftSide, static_cast<float>(walker.mHeight) * shape.mCellHeight, -leftSide);

    return shape;
}

bool canAlign(const WalkerShape& walker) {
    return walker.mHeight >= walker.mClimb && walker.mHeight <= sSky - SolidField::sHeightMost;
}

/// Bounding the full range also bounds the range after a ceiling or a high wall rules out a step.
/// A drop through the column below a neighbour is impossible when the walker is at least a step tall.
template <std::uint32_t Layers>
std::uint16_t getSlope(
    const std::uint16_t* const floors,
    const std::uint16_t* const up,
    const std::uint16_t* const down,
    const std::size_t count
) {
    static_assert(Layers == 1 || Layers == 2);
    const std::uint16_t* const left = floors - Layers;
    std::uint16_t step = 0;
    for (std::size_t i = 0; i < count; ++i) {
        const std::uint16_t high = std::max({ floors[i], left[i], floors[i + Layers], up[i], down[i] });
        const std::uint16_t low = std::min({ floors[i], left[i], floors[i + Layers], up[i], down[i] });
        step = std::max(step, static_cast<std::uint16_t>(high - low));
    }
    return step;
}

template <std::uint32_t Layers>
bool isContinuous(const SolidField& solid, const WalkerShape& walker) {
    const std::size_t count = solid.mShape.getColumnCount();
    if (solid.getCount() != count * Layers) {
        return false;
    }
    for (std::uint32_t j = 0; j < Layers; ++j) {
        if (solid.mAreas[j] == 0) {
            return false;
        }
    }
    const auto across = static_cast<std::size_t>(solid.mShape.mAcross);
    for (std::size_t row = 0; row < count; row += across) {
        bool valid = true;
        for (std::size_t i = 0; i < across; ++i) {
            const auto column = row + i;
            valid &= solid.mColumns[column] == static_cast<std::uint32_t>(column) * Layers;
            for (std::size_t k = 0; k < Layers; ++k) {
                valid &= solid.mAreas[column * Layers + k] == solid.mAreas[k];
            }
            if constexpr (Layers == 2) {
                valid &= solid.mLower[column * Layers + 1] - solid.mUpper[column * Layers]
                    >= walker.mHeight + walker.mClimb;
            }
        }
        if (!valid) {
            return false;
        }
    }
    const std::size_t stride = across * Layers;
    for (std::size_t row = stride; row < solid.getCount() - stride; row += stride) {
        const auto* const floors = solid.mUpper.data() + row + Layers;
        if (getSlope<Layers>(floors, floors - stride, floors + stride, stride - std::size_t{ 2 } * Layers)
            > walker.mClimb) {
            return false;
        }
    }
    return true;
}

constexpr std::uint32_t sColumns = 8;

/// When the same number of floors continues on all four sides, those floors line up in memory. Test eight
/// columns together. Anything irregular goes through the general ledge test.
template <std::uint32_t Layers>
bool isOpenRun(const SolidField& solid, const std::size_t here, const WalkerShape& walker) {
    const auto across = static_cast<std::size_t>(solid.mShape.mAcross);
    const auto& columns = solid.mColumns;
    const std::uint32_t begin = columns[here];
    const std::uint32_t above = columns[here - across];
    const std::uint32_t below = columns[here + across];
    bool regular
        = begin - columns[here - 1] == Layers && columns[here + sColumns + 1] - begin == (sColumns + 1) * Layers;
    for (std::uint32_t i = 1; i <= sColumns; ++i) {
        regular &= columns[here + i] == begin + Layers * i;
        regular &= columns[here - across + i] == above + Layers * i;
        regular &= columns[here + across + i] == below + Layers * i;
    }
    if (!regular) {
        return false;
    }

    const auto* const floors = solid.mUpper.data();
    const std::int32_t step = getSlope<Layers>(floors + begin, floors + above, floors + below, sColumns * Layers);
    std::uint8_t area = std::numeric_limits<std::uint8_t>::max();
    for (std::uint32_t i = 0; i < sColumns * Layers; ++i) {
        area = std::min(area, solid.mAreas[begin + i]);
    }
    if constexpr (Layers == 2) {
        // A gap a step taller than the walker leaves room across the highest step it can take.
        const auto gap
            = [&](const std::size_t at) { return static_cast<std::uint16_t>(solid.mLower[at + 1] - solid.mUpper[at]); };
        std::uint16_t clearance = std::min(gap(begin - 2), gap(begin + sColumns * 2));
        for (std::uint32_t i = 0; i < sColumns * 2; i += 2) {
            clearance = std::min({ clearance, gap(begin + i), gap(above + i), gap(below + i) });
        }
        if (clearance < walker.mHeight + walker.mClimb) {
            return false;
        }
    }
    return step <= walker.mClimb && area != 0;
}

/// Open one row ahead so the four sides are known while the floors are still near in memory.
class OpenColumns {
public:
    OpenColumns(const SolidField& solid, const WalkerShape& walker, OpenField& open)
        : mSolid(solid)
        , mWalker(walker)
        , mOpen(open)
        , mCeilings(solid.getCount(), sSky) {}

    void fill();

private:
    const SolidField& mSolid;
    const WalkerShape& mWalker;
    OpenField& mOpen;
    std::vector<std::int32_t> mCeilings;
    std::uint32_t mCount = 0;

    void openRow(std::int32_t row, std::span<std::uint8_t> runs);
    void openColumn(std::size_t here, std::size_t out);
    template <std::uint32_t Layers>
    void copyRun(std::uint32_t begin, std::size_t out);
    void joinRow(std::size_t row, std::span<const std::uint8_t> runs);
    bool joinRun(std::size_t here, std::uint32_t layers);
    void joinColumn(std::size_t here);
};

void OpenColumns::openColumn(const std::size_t here, const std::size_t out) {
    const std::uint32_t begin = mSolid.mColumns[here];
    const std::uint32_t end = mSolid.mColumns[here + 1];
    mOpen.mColumns[out] = mCount;
    if (begin == end) {
        return;
    }
    Sides sides = getSides(mSolid.mColumns, here, static_cast<std::size_t>(mSolid.mShape.mAcross));
    for (std::uint32_t place = begin; place < end; ++place) {
        const std::uint8_t area = getWalkedArea(mSolid, place, begin, mWalker.mClimb);
        const std::int32_t floor = mSolid.mUpper[place];
        const std::int32_t ceiling = getCeiling(mSolid, place, end);
        if (area == 0 || ceiling - floor < mWalker.mHeight || isLedge(mSolid, sides, floor, ceiling, mWalker)) {
            continue;
        }
        mOpen.mFloors[mCount] = mSolid.mUpper[place];
        mOpen.mAreas[mCount] = area;
        mCeilings[mCount] = ceiling;
        ++mCount;
    }
}

template <std::uint32_t Layers>
void OpenColumns::copyRun(const std::uint32_t begin, const std::size_t out) {
    for (std::uint32_t i = 0; i < sColumns; ++i) {
        mOpen.mColumns[out + i] = mCount + i * Layers;
    }
    constexpr std::uint32_t count = sColumns * Layers;
    std::copy_n(mSolid.mUpper.data() + begin, count, mOpen.mFloors.data() + mCount);
    std::copy_n(mSolid.mAreas.data() + begin, count, mOpen.mAreas.data() + mCount);
    if constexpr (Layers == 2) {
        for (std::uint32_t i = 0; i < count; i += 2) {
            mCeilings[mCount + i] = mSolid.mLower[begin + i + 1];
        }
    }
    mCount += count;
}

void OpenColumns::openRow(const std::int32_t row, const std::span<std::uint8_t> runs) {
    const auto across = runs.size();
    const std::int32_t left = mSolid.mShape.mBorder - mWalker.mBorder;
    const std::size_t source = mSolid.mShape.getColumn(left, left + row);
    const std::size_t first = mOpen.mShape.getColumn(0, row);
    const bool tryRuns = canAlign(mWalker);
    mOpen.mColumns[first] = mCount;
    for (std::size_t x = 1; x + 1 < across; x += sColumns) {
        const std::size_t here = source + x;
        const std::size_t out = first + x;
        runs[x] = 0;
        const std::size_t width = std::min<std::size_t>(sColumns, across - 1 - x);
        if (tryRuns && width == sColumns) {
            const std::uint32_t begin = mSolid.mColumns[here];
            if (mSolid.mColumns[here + sColumns] == begin) {
                std::fill_n(mOpen.mColumns.data() + out, sColumns, mCount);
                continue;
            }
            const std::uint32_t layers = mSolid.mColumns[here + 1] - begin;
            if (layers == 1 && isOpenRun<1>(mSolid, here, mWalker)) {
                copyRun<1>(begin, out);
                runs[x] = 1;
                continue;
            }
            if (layers == 2 && isOpenRun<2>(mSolid, here, mWalker)) {
                copyRun<2>(begin, out);
                runs[x] = 2;
                continue;
            }
        }
        for (std::size_t i = 0; i < width; ++i) {
            openColumn(here + i, out + i);
        }
    }
    mOpen.mColumns[first + across - 1] = mCount;
}

/// The solid columns beside the run had the same number of floors. Opening can only remove floors,
/// so the totals tell whether every one survived, in which case each neighbour is at a fixed offset.
bool OpenColumns::joinRun(const std::size_t here, const std::uint32_t layers) {
    const auto stride = static_cast<std::size_t>(mOpen.mShape.mAcross);
    const auto& columns = mOpen.mColumns;
    const std::uint32_t begin = columns[here];
    const std::uint32_t count = sColumns * layers;
    const std::uint32_t above = columns[here - stride];
    const std::uint32_t below = columns[here + stride];
    if (columns[here - stride + sColumns] - above != count || columns[here + stride + sColumns] - below != count
        || begin - columns[here - 1] != layers || columns[here + sColumns + 1] - begin != count + layers) {
        return false;
    }
    for (std::uint32_t i = 0; i < count; ++i) {
        mOpen.mNeighbours[begin + i] = { begin + i - layers, below + i, begin + i + layers, above + i };
    }
    return true;
}

void OpenColumns::joinColumn(const std::size_t here) {
    const std::uint32_t begin = mOpen.mColumns[here];
    const std::uint32_t end = mOpen.mColumns[here + 1];
    if (begin == end) {
        return;
    }
    Sides sides = getSides(mOpen.mColumns, here, static_cast<std::size_t>(mOpen.mShape.mAcross));
    for (std::uint32_t place = begin; place < end; ++place) {
        const std::int32_t floor = mOpen.mFloors[place];
        for (std::size_t direction = 0; direction < sDirections; ++direction) {
            Side& side = sides[direction];
            while (side.mBegin < side.mEnd && floor - mOpen.mFloors[side.mBegin] > mWalker.mClimb) {
                ++side.mBegin;
            }
            for (std::uint32_t beside = side.mBegin; beside < side.mEnd; ++beside) {
                const std::int32_t step = mOpen.mFloors[beside] - floor;
                if (step > mWalker.mClimb) {
                    break;
                }
                if (std::min(mCeilings[place], mCeilings[beside]) - floor - std::max(step, 0) >= mWalker.mHeight) {
                    mOpen.mNeighbours[place][direction] = beside;
                    break;
                }
            }
        }
    }
}

void OpenColumns::joinRow(const std::size_t row, const std::span<const std::uint8_t> runs) {
    const std::size_t across = runs.size();
    const std::size_t first = row * across;
    for (std::size_t x = 1; x + 1 < across; x += sColumns) {
        const std::size_t here = first + x;
        const std::size_t width = std::min<std::size_t>(sColumns, across - 1 - x);
        if (mOpen.mColumns[here] == mOpen.mColumns[here + width] || (runs[x] != 0 && joinRun(here, runs[x]))) {
            continue;
        }
        for (std::size_t i = 0; i < width; ++i) {
            joinColumn(here + i);
        }
    }
}

/// Every interior floor has both neighbours. If a diagonal is missing, the intervening floor is itself
/// on the edge, so its cost of two already beats the diagonal's three.
std::int32_t spread(
    const OpenField& field,
    const std::span<const std::int32_t> distances,
    const std::size_t place,
    const std::size_t direction
) {
    const std::uint32_t a = field.mNeighbours[place][direction];
    const std::uint32_t b = field.mNeighbours[place][turn(direction, 3)];
    const std::uint32_t c = field.mNeighbours[a][turn(direction, 3)];
    const std::uint32_t d = field.mNeighbours[b][turn(direction, 2)];
    const std::int32_t side = std::min(distances[a], distances[b]);
    const std::int32_t corner
        = std::min(distances[c == OpenField::sNone ? a : c], distances[d == OpenField::sNone ? b : d]);
    return std::min(side + 2, corner + 3);
}

void erode(OpenField& field, const std::int32_t radius, const std::span<std::int32_t> distances) {
    assert(radius >= 0);
    if (radius == 0) {
        return;
    }
    constexpr std::int32_t far = std::numeric_limits<std::uint16_t>::max();
    assert(distances.size() == field.getCount());
    for (std::size_t place = 0; place < distances.size(); ++place) {
        const auto& neighbours = field.mNeighbours[place];
        distances[place] = std::ranges::find(neighbours, OpenField::sNone) == neighbours.end()
            ? std::min(far, spread(field, distances, place, 0))
            : 0;
    }
    for (std::size_t place = distances.size(); place-- > 0;) {
        if (distances[place] != 0) {
            distances[place] = std::min(distances[place], spread(field, distances, place, 2));
        }
        if ((distances[place] >> 1) < radius) {
            field.mAreas[place] = 0;
        }
    }
}

void OpenColumns::fill() {
    const FieldShape& shape = mOpen.mShape;
    mOpen.mFloors.resize(mSolid.getCount());
    mOpen.mAreas.resize(mSolid.getCount());
    mOpen.mNeighbours.reserve(mSolid.getCount());
    const auto across = static_cast<std::size_t>(shape.mAcross);
    std::vector<std::uint8_t> runs(2 * across);
    auto previous = std::span(runs).first(across);
    auto current = std::span(runs).last(across);
    openRow(1, previous);
    for (std::int32_t row = 2; row < shape.mRows; ++row) {
        const bool last = row + 1 == shape.mRows;
        const auto end = mCount;
        if (last) {
            std::fill(mOpen.mColumns.end() - shape.mAcross - 1, mOpen.mColumns.end(), end);
        } else {
            openRow(row, current);
        }
        mOpen.mNeighbours.resize(end, { OpenField::sNone, OpenField::sNone, OpenField::sNone, OpenField::sNone });
        joinRow(static_cast<std::size_t>(row - 1), previous);
        std::swap(current, previous);
    }
    mOpen.mFloors.resize(mCount);
    mOpen.mAreas.resize(mCount);
    // The distance passes overwrite ceilings, which are needed only until the last join.
    erode(mOpen, mWalker.mRadius, std::span(mCeilings).first(mCount));
}
} // namespace

FullLayers::FullLayers(const SolidField& solid, const WalkerShape& walker, const std::size_t layers)
    : mShape(getOpenShape(solid, walker))
    , mStride(static_cast<std::size_t>(solid.mShape.mAcross))
    , mAreas(std::span(solid.mAreas).first(layers)) {
    const std::int32_t left = solid.mShape.mBorder - walker.mBorder;
    mFloors = std::span(solid.mUpper).subspan(solid.mShape.getColumn(left, left) * layers);
}

std::optional<FullLayers> FullLayers::find(const SolidField& solid, const WalkerShape& walker) {
    // The outermost column is a brink. One more column of border must remain after erosion for a
    // layer to reach it and for the outline to meet the same area across the edge.
    const auto width = solid.mShape.mAcross - 2 * solid.mShape.mBorder;
    const auto rows = solid.mShape.mRows - 2 * solid.mShape.mBorder;
    if (walker.mBorder - 2 < walker.mRadius || !canAlign(walker) || width < 2 || rows < 2) {
        return std::nullopt;
    }
    // A rectangle takes one turn per exposed side, and a move between them except at its four corners.
    if (4 * (std::int64_t{ width } + rows - 1) >= ContourSettings::sStepsMost) {
        return std::nullopt;
    }
    if (isContinuous<1>(solid, walker)) {
        return FullLayers(solid, walker, 1);
    }
    if (isContinuous<2>(solid, walker)) {
        return FullLayers(solid, walker, 2);
    }
    return std::nullopt;
}

OpenField openGround(const SolidField& solid, const WalkerShape& walker) {
    OpenField open;
    open.mShape = getOpenShape(solid, walker);
    open.mColumns.resize(open.mShape.getColumnCount() + 1);
    if (open.mShape.mRows >= 3 && open.mShape.mAcross >= 3) {
        OpenColumns(solid, walker, open).fill();
    }
    return open;
}
} // namespace Nav
