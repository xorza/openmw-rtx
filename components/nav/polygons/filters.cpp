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

#include "filters.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>

#include "directions.hpp"
#include "heightfield.hpp"

namespace Nav {
namespace {
/// Over a column's last span.
constexpr std::int32_t sSky = 0xffff;

std::int32_t getLower(const Heightfield& field, const std::uint32_t place) {
    return place == Heightfield::sNone ? sSky : static_cast<std::int32_t>(field.getSpan(place).mLower);
}

/// Whether the ground from `floor` to `ceiling` in a column stands on the brink of a drop, or on too steep a slope.
bool isLedge(
    const Heightfield& field,
    const std::int32_t column,
    const std::int32_t row,
    const std::int32_t floor,
    const std::int32_t ceiling,
    const std::int32_t height,
    const std::int32_t climb
) {
    // Of the floors beside it that can be stepped onto.
    std::int32_t lowest = floor;
    std::int32_t highest = floor;
    for (std::size_t direction = 0; direction < sDirections; ++direction) {
        const std::int32_t besideColumn = column + sAcross[direction];
        const std::int32_t besideRow = row + sDown[direction];
        if (besideColumn < 0 || besideRow < 0 || besideColumn >= field.getShape().mAcross
            || besideRow >= field.getShape().mRows) {
            return true;
        }
        std::uint32_t place = field.getFirst(field.getColumn(besideColumn, besideRow));
        // Room to fall past the lowest of the column.
        if (std::min(ceiling, getLower(field, place)) - floor > height) {
            return true;
        }
        while (place != Heightfield::sNone) {
            const Heightfield::Span& beside = field.getSpan(place);
            const auto besideFloor = static_cast<std::int32_t>(beside.mUpper);
            place = beside.mNext;
            if (std::min(ceiling, getLower(field, place)) - std::max(floor, besideFloor) <= height) {
                continue;
            }
            const std::int32_t step = besideFloor - floor;
            if (step < -climb) {
                return true;
            }
            if (step <= climb) {
                lowest = std::min(lowest, besideFloor);
                highest = std::max(highest, besideFloor);
            }
        }
    }
    return highest - lowest > climb;
}
} // namespace

void filterLowObstacles(Heightfield& field, const std::int32_t climb) {
    for (std::size_t column = 0; column < field.getColumnCount(); ++column) {
        // As it was before this filter, so that one low obstacle does not carry the next.
        bool belowIsWalked = false;
        std::uint8_t belowArea = 0;
        std::int32_t belowFloor = 0;
        for (std::uint32_t place = field.getFirst(column); place != Heightfield::sNone;
            place = field.getSpan(place).mNext) {
            const Heightfield::Span& span = field.getSpan(place);
            const bool isWalked = span.mArea != 0;
            const auto floor = static_cast<std::int32_t>(span.mUpper);
            if (!isWalked && belowIsWalked && floor - belowFloor <= climb) {
                field.setArea(place, belowArea);
            }
            belowIsWalked = isWalked;
            belowArea = static_cast<std::uint8_t>(span.mArea);
            belowFloor = floor;
        }
    }
}

void filterLedges(Heightfield& field, const std::int32_t height, const std::int32_t climb) {
    const FieldShape& shape = field.getShape();
    for (std::int32_t row = 0; row < shape.mRows; ++row) {
        for (std::int32_t column = 0; column < shape.mAcross; ++column) {
            std::uint32_t place = field.getFirst(field.getColumn(column, row));
            while (place != Heightfield::sNone) {
                const Heightfield::Span span = field.getSpan(place);
                const auto floor = static_cast<std::int32_t>(span.mUpper);
                if (span.mArea != 0 && isLedge(field, column, row, floor, getLower(field, span.mNext), height, climb)) {
                    field.setArea(place, 0);
                }
                place = span.mNext;
            }
        }
    }
}

void filterLowCeilings(Heightfield& field, const std::int32_t height) {
    for (std::size_t column = 0; column < field.getColumnCount(); ++column) {
        std::uint32_t place = field.getFirst(column);
        while (place != Heightfield::sNone) {
            const Heightfield::Span& span = field.getSpan(place);
            if (getLower(field, span.mNext) - static_cast<std::int32_t>(span.mUpper) < height) {
                field.setArea(place, 0);
            }
            place = span.mNext;
        }
    }
}
} // namespace Nav
