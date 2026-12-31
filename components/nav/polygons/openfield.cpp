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

#include <components/debug/debuglog.hpp>

#include "directions.hpp"
#include "heightfield.hpp"

namespace Nav {
namespace {
/// How many floors of a column a neighbour can be found on.
constexpr std::uint32_t sFloorsMost = 63;

constexpr std::int32_t sSky = 0xffff;

/// The most that is told of the room over a floor.
constexpr std::int32_t sRoomMost = 0xff;

std::size_t countWalked(const Heightfield& solid) {
    std::size_t count = 0;
    for (std::size_t column = 0; column < solid.getColumnCount(); ++column) {
        for (std::uint32_t place = solid.getFirst(column); place != Heightfield::sNone;
            place = solid.getSpan(place).mNext) {
            count += solid.getSpan(place).mArea != 0 ? 1 : 0;
        }
    }
    return count;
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
} // namespace

OpenField openSpans(const Heightfield& solid, const std::int32_t height, const std::int32_t climb) {
    const FieldShape& shape = solid.getShape();
    OpenField open;
    open.mShape = shape;
    open.mShape.mMost.y() += static_cast<float>(height) * shape.mCellHeight;

    const std::size_t count = countWalked(solid);
    open.mColumns.reserve(solid.getColumnCount() + 1);
    open.mFloors.reserve(count);
    open.mAreas.reserve(count);
    std::vector<std::uint8_t> rooms;
    rooms.reserve(count);
    for (std::size_t column = 0; column < solid.getColumnCount(); ++column) {
        open.mColumns.push_back(static_cast<std::uint32_t>(open.mFloors.size()));
        for (std::uint32_t place = solid.getFirst(column); place != Heightfield::sNone;) {
            const Heightfield::Span& span = solid.getSpan(place);
            place = span.mNext;
            if (span.mArea == 0) {
                continue;
            }
            const auto floor = static_cast<std::int32_t>(span.mUpper);
            const std::int32_t ceiling
                = place == Heightfield::sNone ? sSky : static_cast<std::int32_t>(solid.getSpan(place).mLower);
            open.mFloors.push_back(static_cast<std::uint16_t>(floor));
            open.mAreas.push_back(static_cast<std::uint8_t>(span.mArea));
            rooms.push_back(static_cast<std::uint8_t>(std::min(ceiling - floor, sRoomMost)));
        }
    }
    open.mColumns.push_back(static_cast<std::uint32_t>(open.mFloors.size()));

    std::uint32_t floorsMost = 0;
    open.mNeighbours.resize(count, { OpenField::sNone, OpenField::sNone, OpenField::sNone, OpenField::sNone });
    for (std::int32_t row = 0; row < shape.mRows; ++row) {
        for (std::int32_t column = 0; column < shape.mAcross; ++column) {
            const std::size_t here = open.getColumn(column, row);
            const std::uint32_t hereBegin = open.mColumns[here];
            const std::uint32_t hereEnd = open.mColumns[here + 1];
            if (hereBegin == hereEnd) {
                continue;
            }
            for (std::size_t direction = 0; direction < sDirections; ++direction) {
                const std::int32_t besideColumn = column + sAcross[direction];
                const std::int32_t besideRow = row + sDown[direction];
                if (besideColumn < 0 || besideRow < 0 || besideColumn >= shape.mAcross || besideRow >= shape.mRows) {
                    continue;
                }
                const std::size_t there = open.getColumn(besideColumn, besideRow);
                const std::uint32_t thereBegin = open.mColumns[there];
                const std::uint32_t thereEnd = open.mColumns[there + 1];
                for (std::uint32_t place = hereBegin; place < hereEnd; ++place) {
                    const std::int32_t floor = open.mFloors[place];
                    const std::int32_t ceiling = floor + rooms[place];
                    for (std::uint32_t beside = thereBegin; beside < thereEnd; ++beside) {
                        const std::int32_t besideFloor = open.mFloors[beside];
                        if (besideFloor - floor > climb) {
                            break;
                        }
                        if (besideFloor - floor < -climb
                            || std::min(ceiling, besideFloor + rooms[beside]) - std::max(floor, besideFloor) < height) {
                            continue;
                        }
                        const std::uint32_t level = beside - thereBegin;
                        if (level >= sFloorsMost) {
                            floorsMost = std::max(floorsMost, level + 1);
                            continue;
                        }
                        open.mNeighbours[place][direction] = beside;
                        break;
                    }
                }
            }
        }
    }
    if (floorsMost != 0) {
        Log(Debug::Warning) << "A column has " << floorsMost << " floors, of which " << sFloorsMost << " are joined";
    }
    return open;
}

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
