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

#include <components/common/bytes/bytebuffer.hpp>

#include "contours.hpp"
#include "directions.hpp"
#include "fulllayers.hpp"
#include "solidfield.hpp"

namespace Nav {
namespace {
/// Over a column's last span: further up than any walker is tall.
constexpr std::int32_t sSky = std::numeric_limits<std::int32_t>::max() / 2;

std::int32_t getCeiling(const SolidField& solid, const std::uint32_t place, const std::uint32_t columnEnd) {
    return place + 1 == columnEnd ? sSky : solid.mLower[place + 1];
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

Sides getSides(const std::span<const std::uint32_t> columns, const std::size_t here, const std::size_t across) {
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
    const std::int32_t limit = floor + std::min(walker.mClimb, ceiling - floor - walker.mHeight - 1);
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
        // The next solid starts above the walker's head. Only a taller step could reach its top.
        std::uint32_t place = side.mBegin;
        do {
            const std::int32_t beside = solid.mUpper[place];
            if (beside > limit) {
                break;
            }
            const auto top = getCeiling(solid, place, end);
            if (top - beside > walker.mHeight) {
                lowest = std::min(lowest, beside);
                highest = std::max(highest, beside);
            }
        } while (walker.mClimb > walker.mHeight && ++place < end);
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
std::int32_t getSlope(
    const std::size_t layers,
    const std::int32_t* const floors,
    const std::int32_t* const up,
    const std::int32_t* const down,
    const std::size_t count
) {
    const std::int32_t* const left = floors - layers;
    std::int32_t step = 0;
    for (std::size_t i = 0; i < count; ++i) {
        const std::int32_t high = std::max({ floors[i], left[i], floors[i + layers], up[i], down[i] });
        const std::int32_t low = std::min({ floors[i], left[i], floors[i + layers], up[i], down[i] });
        step = std::max(step, high - low);
    }
    return step;
}

bool isContinuous(
    const SolidField& solid,
    const WalkerShape& walker,
    const std::size_t first,
    const std::size_t layers
) {
    const auto crop = static_cast<std::size_t>(solid.mShape.mBorder - walker.mBorder);
    const auto across = static_cast<std::size_t>(solid.mShape.mAcross);
    const auto width = across - 2 * crop;
    const auto rows = static_cast<std::size_t>(solid.mShape.mRows) - 2 * crop;
    // Rows may start past unused spans outside this walker's border. The borrowed heights
    // still need a fixed stride between those starts.
    const auto* const columns = solid.mColumns.data() + first;
    const std::size_t count = (rows - 1) * across + width;
    if (columns[count] - columns[0] != count * layers) {
        return false;
    }
    const auto* const pattern = solid.mAreas.data() + columns[0];
    for (std::size_t i = 0; i < layers; ++i) {
        if (pattern[i] == 0) {
            return false;
        }
    }
    // Comparing the area sequence a column apart tests every layer at once.
    for (std::size_t row = 0; row < count; row += across) {
        const auto* const areas = pattern + row * layers;
        if (!std::equal(areas, areas + layers, pattern) || !std::equal(areas + layers, areas + width * layers, areas)) {
            return false;
        }
        bool valid = true;
        for (std::size_t i = 0; i <= width; ++i) {
            valid &= columns[row + i] == columns[0] + static_cast<std::uint32_t>((row + i) * layers);
        }
        if (!valid) {
            return false;
        }
    }
    if (layers > 1) {
        const auto clearance = walker.mHeight + walker.mClimb;
        for (std::size_t row = 0; row < count; row += across) {
            const std::size_t end = columns[row + width];
            for (std::size_t column = columns[row]; column < end; column += layers) {
                for (std::size_t i = 1; i < layers; ++i) {
                    if (solid.mLower[column + i] - solid.mUpper[column + i - 1] < clearance) {
                        return false;
                    }
                }
            }
        }
    }
    const std::size_t stride = across * layers;
    for (std::size_t row = across; row + across < count; row += across) {
        const auto* const floors = solid.mUpper.data() + columns[row] + layers;
        if (getSlope(layers, floors, floors - stride, floors + stride, (width - 2) * layers) > walker.mClimb) {
            return false;
        }
    }
    return true;
}

constexpr std::uint32_t sColumns = 8;

enum class Run { Irregular, Filter, Complete };

/// A neighbour on the same layer is within one step. Its bottom blocks any drop to a layer below,
/// and the layer above starts too high to fit under this ceiling, since a step is at most a walker's height.
/// Missing clearance and unwalkable areas can still rule out individual floors.
Run checkRun(const SolidField& solid, const std::size_t here, const WalkerShape& walker, const std::uint32_t layers) {
    const auto across = static_cast<std::size_t>(solid.mShape.mAcross);
    const auto& columns = solid.mColumns;
    const std::uint32_t begin = columns[here];
    const std::uint32_t above = columns[here - across];
    const std::uint32_t below = columns[here + across];
    if (begin - columns[here - 1] != layers || columns[here + sColumns + 1] - begin != (sColumns + 1) * layers) {
        return Run::Irregular;
    }
    bool regular = true;
    for (std::uint32_t i = 1; i <= sColumns; ++i) {
        regular &= columns[here + i] - columns[here + i - 1] == layers;
        regular &= columns[here - across + i] - columns[here - across + i - 1] == layers;
        regular &= columns[here + across + i] - columns[here + across + i - 1] == layers;
    }
    if (!regular) {
        return Run::Irregular;
    }

    const auto* const floors = solid.mUpper.data();
    const std::int32_t step
        = getSlope(layers, floors + begin, floors + above, floors + below, static_cast<std::size_t>(sColumns) * layers);
    if (step > walker.mClimb) {
        return Run::Irregular;
    }
    if (layers > 2) {
        return Run::Filter;
    }
    std::uint8_t area = std::numeric_limits<std::uint8_t>::max();
    for (std::uint32_t i = 0; i < sColumns * layers; ++i) {
        area = std::min(area, solid.mAreas[begin + i]);
    }
    if (layers == 2) {
        // A gap a step taller than the walker leaves room across the highest step it can take.
        const auto gap = [&](const std::size_t at) { return solid.mLower[at + 1] - solid.mUpper[at]; };
        std::int32_t clearance = std::min(gap(begin - 2), gap(begin + sColumns * 2));
        for (std::uint32_t i = 0; i < sColumns * 2; i += 2) {
            clearance = std::min({ clearance, gap(begin + i), gap(above + i), gap(below + i) });
        }
        if (clearance < walker.mHeight + step) {
            return Run::Filter;
        }
    }
    return area == 0 ? Run::Filter : Run::Complete;
}

/// Open one row ahead so the four sides are known while the floors are still near in memory.
class OpenColumns {
public:
    OpenColumns(const SolidField& solid, const WalkerShape& walker, OpenField& open)
        : mSolid(solid)
        , mWalker(walker)
        , mOpen(open)
        , mCeilings(solid.getCount() + 1) {}

    void fill();

private:
    const SolidField& mSolid;
    const WalkerShape& mWalker;
    OpenField& mOpen;
    std::vector<std::int32_t, DefaultInitAllocator<std::int32_t>> mCeilings;
    std::uint32_t mCount = 0;

    void openRow(std::int32_t row, std::span<std::uint8_t> runs);
    void openColumn(std::size_t here, std::size_t out);
    void append(std::int32_t floor, std::uint8_t area, std::int32_t ceiling);
    void filterRun(std::uint32_t first, std::size_t out, std::uint32_t layers);
    template <std::uint32_t Layers>
    void copyRun(std::uint32_t begin, std::size_t out);
    void joinRow(std::size_t row, std::span<const std::uint8_t> runs);
    bool joinRun(std::size_t here, std::uint32_t layers);
    void joinColumn(std::size_t here);
};

void OpenColumns::append(const std::int32_t floor, const std::uint8_t area, const std::int32_t ceiling) {
    mOpen.mFloors[mCount] = floor;
    mOpen.mAreas[mCount] = area;
    mCeilings[mCount] = ceiling;
    ++mCount;
}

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
        append(floor, area, ceiling);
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
            mCeilings[mCount + i + 1] = sSky;
        }
    } else {
        std::fill_n(mCeilings.data() + mCount, count, sSky);
    }
    mCount += count;
}

void OpenColumns::filterRun(const std::uint32_t first, const std::size_t out, const std::uint32_t layers) {
    for (std::uint32_t i = 0; i < sColumns; ++i) {
        const auto begin = first + layers * i;
        mOpen.mColumns[out + i] = mCount;
        for (std::uint32_t j = 0; j < layers; ++j) {
            const auto place = begin + j;
            const auto area = getWalkedArea(mSolid, place, begin, mWalker.mClimb);
            const auto floor = mSolid.mUpper[place];
            const auto ceiling = getCeiling(mSolid, place, begin + layers);
            if (area == 0 || ceiling - floor < mWalker.mHeight) {
                continue;
            }
            append(floor, area, ceiling);
        }
    }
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
            const Run run = checkRun(mSolid, here, mWalker, layers);
            if (run == Run::Complete) {
                if (layers == 1) {
                    copyRun<1>(begin, out);
                } else {
                    assert(layers == 2);
                    copyRun<2>(begin, out);
                }
                runs[x] = static_cast<std::uint8_t>(layers);
                continue;
            }
            if (run == Run::Filter) {
                // The joining shortcut is optional. A stack too deep for a byte is joined column by column.
                const auto start = mCount;
                filterRun(begin, out, layers);
                if (layers > 2 && layers <= std::numeric_limits<std::uint8_t>::max()
                    && mCount - start == sColumns * layers) {
                    runs[x] = static_cast<std::uint8_t>(layers);
                }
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
    // Single and double layers already passed the clearance test before copying.
    if (layers > 2) {
        const auto minimum = mWalker.mHeight + mWalker.mClimb;
        const auto hasClearance = [&](const std::size_t first, const std::size_t length) {
            for (std::size_t i = first; i < first + length; ++i) {
                if (mCeilings[i] - mOpen.mFloors[i] < minimum) {
                    return false;
                }
            }
            return true;
        };
        if (!hasClearance(begin - layers, count + 2 * layers) || !hasClearance(above, count)
            || !hasClearance(below, count)) {
            return false;
        }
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
        const std::int32_t head = floor + mWalker.mHeight;
        const std::int32_t lowest = floor - mWalker.mClimb;
        const std::int32_t highest = floor + std::min(mWalker.mClimb, mCeilings[place] - head);
        // Both floors already fit the walker. A step up needs room on this side, a step down on the other.
        // The two lower bounds rise with the floor, so a gap passed over can never be used further up.
        OpenField::Neighbours adjacent;
        adjacent.fill(OpenField::sNone);
        for (std::size_t direction = 0; direction < sDirections; ++direction) {
            Side& side = sides[direction];
            while (side.mBegin < side.mEnd) {
                const std::uint32_t beside = side.mBegin;
                const std::int32_t otherFloor = mOpen.mFloors[beside];
                if (otherFloor >= lowest && mCeilings[beside] >= head) {
                    if (otherFloor <= highest) {
                        adjacent[direction] = beside;
                    }
                    break;
                }
                ++side.mBegin;
            }
        }
        mOpen.mNeighbours[place] = adjacent;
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

/// Takes out each link that does not lead back. A walker lower than its step gets from a floor down onto one whose own
/// way up leads to the floor beneath the first, and a region is ground that is joined both ways, one floor a column.
void dropOneWay(OpenField& field) {
    for (std::uint32_t place = 0; place < field.getCount(); ++place) {
        for (std::size_t direction = 0; direction < sDirections; ++direction) {
            std::uint32_t& beside = field.mNeighbours[place][direction];
            if (beside != OpenField::sNone && field.mNeighbours[beside][turn(direction, 2)] != place) {
                beside = OpenField::sNone;
            }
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
    const std::int32_t side = std::min(distances[a + 1], distances[b + 1]);
    const std::int32_t corner = std::min(distances[c + 1], distances[d + 1]);
    return std::min(side + 2, corner + 3);
}

void erode(OpenField& field, const std::int32_t radius, const std::span<std::int32_t> padded) {
    assert(radius >= 0);
    if (radius == 0) {
        return;
    }
    constexpr std::int32_t far = std::numeric_limits<std::uint16_t>::max();
    // Indexing one past each neighbour lets a missing diagonal wrap to the spare entry.
    static_assert(OpenField::sNone + 1 == 0);
    assert(padded.size() == field.getCount() + 1);
    padded[0] = far;
    const auto distances = padded.subspan(1);
    for (std::size_t place = 0; place < distances.size(); ++place) {
        const auto& neighbours = field.mNeighbours[place];
        distances[place] = std::ranges::find(neighbours, OpenField::sNone) == neighbours.end()
            ? std::min(far, spread(field, padded, place, 0))
            : 0;
    }
    for (std::size_t place = distances.size(); place-- > 0;) {
        if (distances[place] != 0) {
            distances[place] = std::min(spread(field, padded, place, 2), distances[place]);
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
    mOpen.mNeighbours.resize(mSolid.getCount());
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
        joinRow(static_cast<std::size_t>(row - 1), previous);
        std::swap(current, previous);
    }
    mOpen.mNeighbours.resize(mCount);
    mOpen.mFloors.resize(mCount);
    mOpen.mAreas.resize(mCount);
    if (mWalker.mHeight < mWalker.mClimb) {
        dropOneWay(mOpen);
    }
    // The distance passes overwrite ceilings, which are needed only until the last join.
    erode(mOpen, mWalker.mRadius, std::span(mCeilings).first(static_cast<std::size_t>(mCount) + 1));
}
} // namespace

FullLayers::FullLayers(
    const SolidField& solid,
    const WalkerShape& walker,
    const std::size_t first,
    const std::size_t layers
)
    : mShape(getOpenShape(solid, walker))
    , mStride(static_cast<std::size_t>(solid.mShape.mAcross))
    , mFloors(std::span(solid.mUpper).subspan(solid.mColumns[first]))
    , mAreas(std::span(solid.mAreas).subspan(solid.mColumns[first], layers)) {}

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
    const auto crop = solid.mShape.mBorder - walker.mBorder;
    assert(crop >= 0);
    const auto first = solid.mShape.getColumn(crop, crop);
    const std::size_t layers = solid.mColumns[first + 1] - solid.mColumns[first];
    if (layers > 0 && layers < OpenField::sBorderRegion && isContinuous(solid, walker, first, layers)) {
        return FullLayers(solid, walker, first, layers);
    }
    return std::nullopt;
}

void openGround(const SolidField& solid, const WalkerShape& walker, OpenField& open) {
    open.mFloors.clear();
    open.mNeighbours.clear();
    open.mAreas.clear();
    open.mRegions.clear();
    open.mEdges.clear();
    open.mLastRegion = 0;
    open.mShape = getOpenShape(solid, walker);
    open.mColumns.resize(open.mShape.getColumnCount() + 1);
    if (open.mShape.mRows < 3 || open.mShape.mAcross < 3) {
        std::ranges::fill(open.mColumns, 0);
        return;
    }
    // The outer row has no neighbours on one side. Only the rows below it are opened.
    std::fill_n(open.mColumns.begin(), open.mShape.mAcross, 0);
    OpenColumns(solid, walker, open).fill();
}
} // namespace Nav
