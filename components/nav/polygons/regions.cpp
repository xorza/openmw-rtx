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

#include "regions.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <utility>
#include <vector>

#include <components/debug/debuglog.hpp>

#include "directions.hpp"
#include "openfield.hpp"

namespace Nav {
namespace {
constexpr std::uint32_t sNone = OpenField::sNone;

/// How many levels are sorted into stacks at once.
constexpr std::size_t sStacks = 8;

/// How many places a region grows over at each level before new ones begin.
constexpr std::int32_t sGrowthMost = 8;

/// The most steps along a region's edge. Two floors may each be stepped to from another one, so a walk need not come
/// back to where it began.
constexpr std::int32_t sStepsMost = 40000;

bool isBorder(const std::uint16_t region) {
    return (region & OpenField::sBorderRegion) != 0;
}

/// How far each place lies from an edge of its area, evened out over those around it.
std::vector<std::uint16_t> measureDistances(const OpenField& field, std::uint16_t& most) {
    std::vector<std::uint16_t> sharp(field.getCount(), std::numeric_limits<std::uint16_t>::max());
    for (std::size_t place = 0; place < sharp.size(); ++place) {
        for (const std::uint32_t beside : field.mNeighbours[place]) {
            if (beside == sNone || field.mAreas[beside] != field.mAreas[place]) {
                sharp[place] = 0;
                break;
            }
        }
    }
    spreadDistances(field, sharp);
    most = sharp.empty() ? std::uint16_t{ 0 } : *std::ranges::max_element(sharp);

    std::vector<std::uint16_t> even(sharp.size());
    for (std::size_t place = 0; place < sharp.size(); ++place) {
        const std::int32_t own = sharp[place];
        if (own <= 2) {
            even[place] = sharp[place];
            continue;
        }
        std::int32_t sum = own;
        for (std::size_t direction = 0; direction < sDirections; ++direction) {
            const std::uint32_t beside = field.mNeighbours[place][direction];
            if (beside == sNone) {
                sum += 2 * own;
                continue;
            }
            const std::uint32_t corner = field.mNeighbours[beside][turn(direction, 1)];
            sum += sharp[beside] + (corner == sNone ? own : sharp[corner]);
        }
        even[place] = static_cast<std::uint16_t>((sum + 5) / 9);
    }
    return even;
}

/// The regions as they grow, from the places furthest from an edge down.
class Watershed {
public:
    Watershed(const OpenField& field, std::vector<std::uint16_t> distances)
        : mField(field)
        , mDistances(std::move(distances))
        , mRegions(field.getCount())
        , mReached(field.getCount()) {}

    std::vector<std::uint16_t>& getRegions() { return mRegions; }

    /// Gives the ground of columns `[firstColumn, lastColumn)` and rows `[firstRow, lastRow)` to a region of the
    /// border.
    void paintBorder(
        std::int32_t firstColumn,
        std::int32_t lastColumn,
        std::int32_t firstRow,
        std::int32_t lastRow,
        std::uint16_t region
    );

    /// Sorts `ground` into `stacks`, the first for `level` and each next for one two lower. What lies lower yet is left
    /// out, and what a region has by now leaves `ground` as well.
    void sortByLevel(
        std::uint16_t level,
        std::vector<std::uint32_t>& ground,
        std::array<std::vector<std::uint32_t>, sStacks>& stacks
    ) const;

    /// Grows the regions over the places of `stack`, those they took becoming `sNone`. Without end at a level of
    /// nought.
    void grow(std::uint16_t level, std::vector<std::uint32_t>& stack);

    /// Begins `region` at `place`, over what of its area lies no lower than `level`. False where another region is
    /// right beside all of it.
    bool flood(std::size_t place, std::uint16_t level, std::uint16_t region);

private:
    struct Taken {
        std::uint32_t mPlace;
        std::uint16_t mRegion;
        std::uint16_t mReached;
    };

    const OpenField& mField;
    std::vector<std::uint16_t> mDistances;
    std::vector<std::uint16_t> mRegions;

    /// How far each place lies from where its region began.
    std::vector<std::uint16_t> mReached;
    std::vector<std::uint32_t> mStack;
    std::vector<Taken> mTaken;

    /// Whether a region other than `region` has ground of `area` beside `place`, at a side or at a corner.
    bool isBesideAnother(std::size_t place, std::uint16_t region) const;
};

void Watershed::paintBorder(
    const std::int32_t firstColumn,
    const std::int32_t lastColumn,
    const std::int32_t firstRow,
    const std::int32_t lastRow,
    const std::uint16_t region
) {
    for (std::int32_t row = firstRow; row < lastRow; ++row) {
        for (std::int32_t column = firstColumn; column < lastColumn; ++column) {
            const std::size_t at = mField.mShape.getColumn(column, row);
            for (std::uint32_t place = mField.mColumns[at]; place < mField.mColumns[at + 1]; ++place) {
                if (mField.mAreas[place] != 0) {
                    mRegions[place] = static_cast<std::uint16_t>(region | OpenField::sBorderRegion);
                }
            }
        }
    }
}

void Watershed::sortByLevel(
    const std::uint16_t level,
    std::vector<std::uint32_t>& ground,
    std::array<std::vector<std::uint32_t>, sStacks>& stacks
) const {
    for (std::vector<std::uint32_t>& stack : stacks) {
        stack.clear();
    }
    std::erase_if(ground, [&](const std::uint32_t place) { return mRegions[place] != 0; });
    const std::int32_t first = level / 2;
    for (const std::uint32_t place : ground) {
        const std::int32_t below = first - mDistances[place] / 2;
        if (std::cmp_less(below, sStacks)) {
            stacks[static_cast<std::size_t>(std::max(below, 0))].push_back(place);
        }
    }
}

void Watershed::grow(const std::uint16_t level, std::vector<std::uint32_t>& stack) {
    for (std::int32_t growth = 0; level == 0 || growth < sGrowthMost; ++growth) {
        mTaken.clear();
        for (std::uint32_t& place : stack) {
            if (place == sNone) {
                continue;
            }
            std::uint16_t region = 0;
            std::int32_t reached = std::numeric_limits<std::uint16_t>::max();
            for (const std::uint32_t beside : mField.mNeighbours[place]) {
                if (beside == sNone || mField.mAreas[beside] != mField.mAreas[place] || mRegions[beside] == 0
                    || isBorder(mRegions[beside])) {
                    continue;
                }
                if (mReached[beside] + 2 < reached) {
                    region = mRegions[beside];
                    reached = mReached[beside] + 2;
                }
            }
            if (region != 0) {
                mTaken.push_back(
                    { .mPlace = place, .mRegion = region, .mReached = static_cast<std::uint16_t>(reached) }
                );
                place = sNone;
            }
        }
        if (mTaken.empty()) {
            return;
        }
        // Only now, so that a round's order does not matter.
        for (const Taken& taken : mTaken) {
            mRegions[taken.mPlace] = taken.mRegion;
            mReached[taken.mPlace] = taken.mReached;
        }
    }
}

bool Watershed::isBesideAnother(const std::size_t place, const std::uint16_t region) const {
    const std::uint8_t area = mField.mAreas[place];
    for (std::size_t direction = 0; direction < sDirections; ++direction) {
        const std::uint32_t beside = mField.mNeighbours[place][direction];
        if (beside == sNone || mField.mAreas[beside] != area || isBorder(mRegions[beside])) {
            continue;
        }
        if (mRegions[beside] != 0 && mRegions[beside] != region) {
            return true;
        }
        const std::uint32_t corner = mField.mNeighbours[beside][turn(direction, 1)];
        if (corner != sNone && mField.mAreas[corner] == area && mRegions[corner] != 0 && mRegions[corner] != region) {
            return true;
        }
    }
    return false;
}

bool Watershed::flood(const std::size_t place, const std::uint16_t level, const std::uint16_t region) {
    const std::uint8_t area = mField.mAreas[place];
    const std::int32_t lowest = std::max(level - 2, 0);
    mStack.clear();
    mStack.push_back(static_cast<std::uint32_t>(place));
    mRegions[place] = region;
    mReached[place] = 0;
    bool began = false;
    while (!mStack.empty()) {
        const std::uint32_t at = mStack.back();
        mStack.pop_back();
        if (isBesideAnother(at, region)) {
            mRegions[at] = 0;
            continue;
        }
        began = true;
        for (const std::uint32_t beside : mField.mNeighbours[at]) {
            if (beside != sNone && mField.mAreas[beside] == area && std::cmp_greater_equal(mDistances[beside], lowest)
                && mRegions[beside] == 0) {
                mRegions[beside] = region;
                mReached[beside] = 0;
                mStack.push_back(beside);
            }
        }
    }
    return began;
}

struct Region {
    /// The region it is part of, itself as long as it was not joined, or nought once it is dropped.
    std::uint16_t mId = 0;
    std::uint8_t mArea = 0;

    /// How much ground is its own.
    std::int32_t mSize = 0;

    /// Whether some of it lies over another part of itself.
    bool mOverlaps = false;
    bool mVisited = false;

    /// The regions around its edge in order, nought where it ends.
    std::vector<std::uint16_t> mBeside;

    /// The regions with ground over or under its own.
    std::vector<std::uint16_t> mFloors;
};

/// Leaves of each run of equal neighbours one, the last and the first being neighbours too.
void removeRuns(std::vector<std::uint16_t>& around) {
    for (std::size_t i = 0; i < around.size() && around.size() > 1;) {
        if (around[i] == around[(i + 1) % around.size()]) {
            around.erase(around.begin() + static_cast<std::ptrdiff_t>(i));
        } else {
            ++i;
        }
    }
}

bool holds(const std::vector<std::uint16_t>& regions, const std::uint16_t region) {
    return std::ranges::find(regions, region) != regions.end();
}

void addFloor(Region& region, const std::uint16_t floor) {
    if (!holds(region.mFloors, floor)) {
        region.mFloors.push_back(floor);
    }
}

std::uint16_t getBeside(
    const OpenField& field,
    const std::vector<std::uint16_t>& regions,
    const std::size_t place,
    const std::size_t direction
) {
    const std::uint32_t beside = field.mNeighbours[place][direction];
    return beside == sNone ? std::uint16_t{ 0 } : regions[beside];
}

/// Walks the edge of the region of `place` from its side `direction`, and gives the regions past it.
std::vector<std::uint16_t> walkEdge(
    const OpenField& field,
    const std::vector<std::uint16_t>& regions,
    const std::size_t place,
    const std::size_t direction
) {
    std::vector<std::uint16_t> around{ getBeside(field, regions, place, direction) };
    std::size_t at = place;
    std::size_t facing = direction;
    for (std::int32_t step = 1; step < sStepsMost; ++step) {
        const std::uint16_t beside = getBeside(field, regions, at, facing);
        if (beside == regions[at]) {
            at = field.mNeighbours[at][facing];
            facing = turn(facing, 3);
        } else {
            if (beside != around.back()) {
                around.push_back(beside);
            }
            facing = turn(facing, 1);
        }
        if (at == place && facing == direction) {
            break;
        }
    }
    removeRuns(around);
    return around;
}

/// What each region is made of and what is around it, by its number.
std::vector<Region> gatherRegions(
    const OpenField& field,
    const std::vector<std::uint16_t>& regions,
    const std::uint16_t count
) {
    std::vector<Region> gathered(count);
    for (std::uint16_t id = 0; id < count; ++id) {
        gathered[id].mId = id;
    }
    for (std::size_t column = 0; column + 1 < field.mColumns.size(); ++column) {
        for (std::uint32_t place = field.mColumns[column]; place < field.mColumns[column + 1]; ++place) {
            const std::uint16_t id = regions[place];
            if (id == 0 || isBorder(id)) {
                continue;
            }
            Region& region = gathered[id];
            ++region.mSize;
            for (std::uint32_t other = field.mColumns[column]; other < field.mColumns[column + 1]; ++other) {
                const std::uint16_t floor = regions[other];
                if (other == place || floor == 0 || isBorder(floor)) {
                    continue;
                }
                region.mOverlaps = region.mOverlaps || floor == id;
                addFloor(region, floor);
            }
            if (!region.mBeside.empty()) {
                continue;
            }
            region.mArea = field.mAreas[place];
            for (std::size_t direction = 0; direction < sDirections; ++direction) {
                if (getBeside(field, regions, place, direction) != id) {
                    region.mBeside = walkEdge(field, regions, place, direction);
                    break;
                }
            }
        }
    }
    return gathered;
}

/// Drops each island of regions with less than `least` ground, but for one that reaches the border: how large that is
/// cannot be told here.
void dropIslands(std::vector<Region>& regions, const std::int32_t least) {
    std::vector<std::uint16_t> stack;
    std::vector<std::uint16_t> island;
    for (std::size_t first = 1; first < regions.size(); ++first) {
        if (regions[first].mSize == 0 || regions[first].mVisited) {
            continue;
        }
        bool reachesBorder = false;
        std::int32_t size = 0;
        island.clear();
        regions[first].mVisited = true;
        stack.push_back(static_cast<std::uint16_t>(first));
        while (!stack.empty()) {
            const std::uint16_t id = stack.back();
            stack.pop_back();
            size += regions[id].mSize;
            island.push_back(id);
            for (const std::uint16_t beside : regions[id].mBeside) {
                if (isBorder(beside)) {
                    reachesBorder = true;
                } else if (beside != 0 && !regions[beside].mVisited) {
                    regions[beside].mVisited = true;
                    stack.push_back(beside);
                }
            }
        }
        if (size < least && !reachesBorder) {
            for (const std::uint16_t id : island) {
                regions[id].mSize = 0;
                regions[id].mId = 0;
            }
        }
    }
}

/// Whether `region` and `other` meet along one stretch at most, and nowhere lie over each other.
bool canJoin(const Region& region, const Region& other) {
    return region.mArea == other.mArea && std::ranges::count(region.mBeside, other.mId) <= 1
        && !holds(region.mFloors, other.mId);
}

/// Adds the neighbours of `around` that follow `id` in it, up to where it comes again.
void appendAfter(const std::vector<std::uint16_t>& around, const std::size_t at, std::vector<std::uint16_t>& into) {
    for (std::size_t i = 1; i < around.size(); ++i) {
        into.push_back(around[(at + i) % around.size()]);
    }
}

/// Makes `region` part of `into`. False where the two are not each other's neighbours.
bool join(Region& into, Region& region) {
    const auto inInto = std::ranges::find(into.mBeside, region.mId);
    const auto inRegion = std::ranges::find(region.mBeside, into.mId);
    if (inInto == into.mBeside.end() || inRegion == region.mBeside.end()) {
        return false;
    }
    std::vector<std::uint16_t> around;
    around.reserve(into.mBeside.size() + region.mBeside.size());
    appendAfter(into.mBeside, static_cast<std::size_t>(inInto - into.mBeside.begin()), around);
    appendAfter(region.mBeside, static_cast<std::size_t>(inRegion - region.mBeside.begin()), around);
    removeRuns(around);
    into.mBeside = std::move(around);
    for (const std::uint16_t floor : region.mFloors) {
        addFloor(into, floor);
    }
    into.mSize += region.mSize;
    region.mSize = 0;
    region.mBeside.clear();
    return true;
}

/// Names `to` in place of `from` in all of `regions`.
void rename(std::vector<Region>& regions, const std::uint16_t from, const std::uint16_t to) {
    for (Region& region : regions) {
        if (region.mId == 0) {
            continue;
        }
        if (region.mId == from) {
            region.mId = to;
        }
        if (holds(region.mBeside, from)) {
            std::ranges::replace(region.mBeside, from, to);
            removeRuns(region.mBeside);
        }
        std::ranges::replace(region.mFloors, from, to);
    }
}

/// Joins each region of `most` ground at most, and each that ends nowhere, to its smallest neighbour that takes it.
void joinSmall(std::vector<Region>& regions, const std::int32_t most) {
    for (bool joined = true; joined;) {
        joined = false;
        for (Region& region : regions) {
            if (region.mId == 0 || region.mOverlaps || region.mSize == 0
                || (region.mSize > most && holds(region.mBeside, 0))) {
                continue;
            }
            std::int32_t smallest = std::numeric_limits<std::int32_t>::max();
            std::uint16_t into = region.mId;
            for (const std::uint16_t beside : region.mBeside) {
                if (isBorder(beside)) {
                    continue;
                }
                const Region& other = regions[beside];
                if (other.mId != 0 && !other.mOverlaps && other.mSize < smallest && canJoin(region, other)
                    && canJoin(other, region)) {
                    smallest = other.mSize;
                    into = other.mId;
                }
            }
            if (into != region.mId && join(regions[into], region)) {
                rename(regions, region.mId, into);
                joined = true;
            }
        }
    }
}

/// Joins and drops the regions of `places`, and numbers those left from one on.
std::uint16_t tidyRegions(
    const OpenField& field,
    const RegionSettings& settings,
    const std::uint16_t count,
    std::vector<std::uint16_t>& places
) {
    std::vector<Region> regions = gatherRegions(field, places, count);
    dropIslands(regions, settings.mGroundLeast);
    joinSmall(regions, settings.mJoinedMost);

    std::uint16_t last = 0;
    std::vector<std::uint16_t> numbers(regions.size());
    for (const Region& region : regions) {
        if (region.mId != 0 && numbers[region.mId] == 0) {
            numbers[region.mId] = ++last;
        }
    }
    for (std::uint16_t& place : places) {
        if (!isBorder(place)) {
            place = numbers[regions[place].mId];
        }
    }
    if (const auto overlapping = std::ranges::count_if(regions, &Region::mOverlaps); overlapping != 0) {
        Log(Debug::Warning) << "Regions of the ground that lie over themselves: " << overlapping;
    }
    return last;
}
} // namespace

bool cutRegions(OpenField& field, const RegionSettings& settings) {
    std::uint16_t furthest = 0;
    Watershed watershed(field, measureDistances(field, furthest));

    std::vector<std::uint32_t> ground;
    ground.reserve(field.getCount());
    for (std::size_t place = 0; place < field.getCount(); ++place) {
        if (field.mAreas[place] != 0) {
            ground.push_back(static_cast<std::uint32_t>(place));
        }
    }

    std::uint16_t next = 1;
    if (settings.mBorder > 0) {
        const std::int32_t across = field.mShape.mAcross;
        const std::int32_t rows = field.mShape.mRows;
        const std::int32_t borderAcross = std::min(across, settings.mBorder);
        const std::int32_t borderRows = std::min(rows, settings.mBorder);
        watershed.paintBorder(0, borderAcross, 0, rows, next++);
        watershed.paintBorder(across - borderAcross, across, 0, rows, next++);
        watershed.paintBorder(0, across, 0, borderRows, next++);
        watershed.paintBorder(0, across, rows - borderRows, rows, next++);
    }

    std::array<std::vector<std::uint32_t>, sStacks> stacks;
    std::size_t stack = 0;
    for (std::int32_t level = (furthest + 1) & ~1; level > 0; stack = (stack + 1) % sStacks) {
        level = std::max(level - 2, 0);
        const auto height = static_cast<std::uint16_t>(level);
        if (stack == 0) {
            watershed.sortByLevel(height, ground, stacks);
        } else {
            // What the level above left over.
            for (const std::uint32_t place : stacks[stack - 1]) {
                if (place != sNone && watershed.getRegions()[place] == 0) {
                    stacks[stack].push_back(place);
                }
            }
        }
        for (std::uint32_t& place : stacks[stack]) {
            if (watershed.getRegions()[place] != 0) {
                place = sNone;
            }
        }
        watershed.grow(height, stacks[stack]);
        for (const std::uint32_t place : stacks[stack]) {
            if (place == sNone || watershed.getRegions()[place] != 0) {
                continue;
            }
            if (next == OpenField::sBorderRegion) {
                return false;
            }
            if (watershed.flood(place, height, next)) {
                ++next;
            }
        }
    }
    std::erase_if(ground, [&](const std::uint32_t place) { return watershed.getRegions()[place] != 0; });
    watershed.grow(0, ground);

    field.mBorder = settings.mBorder;
    field.mRegions = std::move(watershed.getRegions());
    field.mLastRegion = tidyRegions(field, settings, next, field.mRegions);
    return true;
}
} // namespace Nav
