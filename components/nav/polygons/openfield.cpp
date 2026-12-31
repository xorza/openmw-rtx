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
#include <vector>

#include <glm/vec3.hpp>

#include "directions.hpp"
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

/// Whether the ground from `floor` to `ceiling` in the column `here`, which has one past each side, stands on the brink
/// of a drop, or on too steep a slope.
bool isLedge(
    const SolidField& solid,
    const std::size_t here,
    const std::int32_t floor,
    const std::int32_t ceiling,
    const WalkerShape& walker
) {
    const auto across = static_cast<std::size_t>(solid.mShape.mAcross);
    // Of the floors beside it that can be stepped onto.
    std::int32_t lowest = floor;
    std::int32_t highest = floor;
    for (const std::size_t there : { here - 1, here + across, here + 1, here - across }) {
        std::uint32_t place = solid.mColumns[there];
        const std::uint32_t end = solid.mColumns[there + 1];
        // Room to fall past the lowest of the column.
        if (std::min(ceiling, place == end ? sSky : std::int32_t{ solid.mLower[place] }) - floor > walker.mHeight) {
            return true;
        }
        for (; place < end; ++place) {
            const std::int32_t beside = solid.mUpper[place];
            if (std::min(ceiling, getCeiling(solid, place, end)) - std::max(floor, beside) <= walker.mHeight) {
                continue;
            }
            const std::int32_t step = beside - floor;
            if (step < -walker.mClimb) {
                return true;
            }
            if (step <= walker.mClimb) {
                lowest = std::min(lowest, beside);
                highest = std::max(highest, beside);
            }
        }
    }
    return highest - lowest > walker.mClimb;
}

/// Lowers the distance at `place` to one by way of `beside` and of what lies past `next` of it.
void spread(
    const OpenField& field,
    const std::size_t place,
    const std::size_t direction,
    const std::size_t next,
    std::vector<std::uint16_t>& distances
) {
    const std::uint32_t beside = field.mNeighbours[place][direction];
    if (beside == OpenField::sNone) {
        return;
    }
    std::int32_t least = std::min<std::int32_t>(distances[place], distances[beside] + 2);
    if (const std::uint32_t corner = field.mNeighbours[beside][next]; corner != OpenField::sNone) {
        least = std::min<std::int32_t>(least, distances[corner] + 3);
    }
    distances[place] = static_cast<std::uint16_t>(least);
}

/// Brings each of `distances` down to its least by way of a neighbour, 2 on for a side and 3 for a corner.
void spreadDistances(const OpenField& field, std::vector<std::uint16_t>& distances) {
    for (std::size_t place = 0; place < distances.size(); ++place) {
        spread(field, place, 0, 3, distances);
        spread(field, place, 3, 2, distances);
    }
    for (std::size_t place = distances.size(); place-- > 0;) {
        spread(field, place, 2, 1, distances);
        spread(field, place, 1, 0, distances);
    }
}
} // namespace

OpenField openGround(const SolidField& solid, const WalkerShape& walker) {
    const std::int32_t left = solid.mShape.mBorder - walker.mBorder;
    assert(left >= 0);
    OpenField open;
    FieldShape& shape = open.mShape;
    shape = solid.mShape;
    shape.mAcross -= 2 * left;
    shape.mRows -= 2 * left;
    shape.mBorder = walker.mBorder;
    const float leftSide = static_cast<float>(left) * shape.mCellSide;
    shape.mLeast += glm::vec3(leftSide, 0, leftSide);
    shape.mMost += glm::vec3(-leftSide, static_cast<float>(walker.mHeight) * shape.mCellHeight, -leftSide);

    open.mColumns.reserve(shape.getColumnCount() + 1);
    open.mFloors.reserve(solid.getCount());
    open.mAreas.reserve(solid.getCount());
    std::vector<std::int32_t> ceilings;
    ceilings.reserve(solid.getCount());
    for (std::int32_t row = 0; row < shape.mRows; ++row) {
        for (std::int32_t column = 0; column < shape.mAcross; ++column) {
            open.mColumns.push_back(static_cast<std::uint32_t>(open.mFloors.size()));
            if (row == 0 || column == 0 || row + 1 == shape.mRows || column + 1 == shape.mAcross) {
                // What lies past it is not known, and may be a drop.
                continue;
            }
            const std::size_t here = solid.mShape.getColumn(left + column, left + row);
            const std::uint32_t begin = solid.mColumns[here];
            const std::uint32_t end = solid.mColumns[here + 1];
            for (std::uint32_t place = begin; place < end; ++place) {
                const std::uint8_t area = getWalkedArea(solid, place, begin, walker.mClimb);
                const std::int32_t floor = solid.mUpper[place];
                const std::int32_t ceiling = getCeiling(solid, place, end);
                if (area == 0 || ceiling - floor < walker.mHeight || isLedge(solid, here, floor, ceiling, walker)) {
                    continue;
                }
                open.mFloors.push_back(solid.mUpper[place]);
                open.mAreas.push_back(area);
                ceilings.push_back(ceiling);
            }
        }
    }
    open.mColumns.push_back(static_cast<std::uint32_t>(open.mFloors.size()));

    // No column of the field's edge holds any, so each that does has one past each side.
    const auto across = static_cast<std::ptrdiff_t>(shape.mAcross);
    const std::array<std::ptrdiff_t, sDirections> past{ -1, across, 1, -across };
    open.mNeighbours.resize(
        open.getCount(), { OpenField::sNone, OpenField::sNone, OpenField::sNone, OpenField::sNone }
    );
    for (std::size_t here = 0; here < shape.getColumnCount(); ++here) {
        const std::uint32_t hereEnd = open.mColumns[here + 1];
        for (std::uint32_t place = open.mColumns[here]; place < hereEnd; ++place) {
            const std::int32_t floor = open.mFloors[place];
            for (std::size_t direction = 0; direction < sDirections; ++direction) {
                const std::size_t there = here + static_cast<std::size_t>(past[direction]);
                const std::uint32_t thereEnd = open.mColumns[there + 1];
                for (std::uint32_t beside = open.mColumns[there]; beside < thereEnd; ++beside) {
                    const std::int32_t step = open.mFloors[beside] - floor;
                    if (step > walker.mClimb) {
                        break;
                    }
                    if (step >= -walker.mClimb
                        && std::min(ceilings[place], ceilings[beside]) - floor - std::max(step, 0) >= walker.mHeight) {
                        open.mNeighbours[place][direction] = beside;
                        break;
                    }
                }
            }
        }
    }
    return open;
}

void erode(OpenField& field, const std::int32_t radius) {
    assert(radius >= 0);
    std::vector<std::uint16_t> distances(field.getCount(), std::numeric_limits<std::uint16_t>::max());
    for (std::size_t place = 0; place < distances.size(); ++place) {
        const bool isInside = field.mAreas[place] != 0
            && std::ranges::none_of(field.mNeighbours[place], [&](const std::uint32_t beside) {
                   return beside == OpenField::sNone || field.mAreas[beside] == 0;
               });
        if (!isInside) {
            distances[place] = 0;
        }
    }
    spreadDistances(field, distances);
    for (std::size_t place = 0; place < distances.size(); ++place) {
        if (distances[place] < 2 * radius) {
            field.mAreas[place] = 0;
        }
    }
}
} // namespace Nav
