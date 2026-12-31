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

#include <cstddef>
#include <cstdint>

#include "contours.hpp"

namespace Nav {
/// After Joseph O'Rourke's "Computational Geometry in C", seen from above.

inline std::size_t getPrevious(const std::size_t i, const std::size_t count) {
    return i == 0 ? count - 1 : i - 1;
}

inline std::size_t getNext(const std::size_t i, const std::size_t count) {
    return i + 1 < count ? i + 1 : 0;
}

/// Twice the area of a triangle, below nought where `c` lies to the left of the line from `a` to `b`.
inline std::int32_t getArea(const ContourCorner& a, const ContourCorner& b, const ContourCorner& c) {
    return (b.mColumn - a.mColumn) * (c.mRow - a.mRow) - (c.mColumn - a.mColumn) * (b.mRow - a.mRow);
}

inline bool isLeft(const ContourCorner& a, const ContourCorner& b, const ContourCorner& c) {
    return getArea(a, b, c) < 0;
}

inline bool isLeftOrOn(const ContourCorner& a, const ContourCorner& b, const ContourCorner& c) {
    return getArea(a, b, c) <= 0;
}

inline bool isSamePlace(const ContourCorner& a, const ContourCorner& b) {
    return a.mColumn == b.mColumn && a.mRow == b.mRow;
}

/// Whether `ab` and `cd` cross at a point inside both.
bool crosses(const ContourCorner& a, const ContourCorner& b, const ContourCorner& c, const ContourCorner& d);

/// Whether they share any point.
bool touches(const ContourCorner& a, const ContourCorner& b, const ContourCorner& c, const ContourCorner& d);

/// Whether a line from `corner` to `to` begins inside the polygon it is a corner of, between the two beside it.
bool isInCone(
    const ContourCorner& previous,
    const ContourCorner& corner,
    const ContourCorner& next,
    const ContourCorner& to
);
} // namespace Nav
