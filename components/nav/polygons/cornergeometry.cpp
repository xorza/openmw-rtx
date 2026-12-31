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

#include "cornergeometry.hpp"

#include <algorithm>

#include "contours.hpp"

namespace Nav {
namespace {
/// Whether `c` lies on `ab`, its ends among it.
bool isBetween(const ContourCorner& a, const ContourCorner& b, const ContourCorner& c) {
    if (getArea(a, b, c) != 0) {
        return false;
    }
    if (a.mColumn != b.mColumn) {
        return std::min(a.mColumn, b.mColumn) <= c.mColumn && c.mColumn <= std::max(a.mColumn, b.mColumn);
    }
    return std::min(a.mRow, b.mRow) <= c.mRow && c.mRow <= std::max(a.mRow, b.mRow);
}
} // namespace

bool crosses(const ContourCorner& a, const ContourCorner& b, const ContourCorner& c, const ContourCorner& d) {
    if (getArea(a, b, c) == 0 || getArea(a, b, d) == 0 || getArea(c, d, a) == 0 || getArea(c, d, b) == 0) {
        return false;
    }
    return isLeft(a, b, c) != isLeft(a, b, d) && isLeft(c, d, a) != isLeft(c, d, b);
}

bool touches(const ContourCorner& a, const ContourCorner& b, const ContourCorner& c, const ContourCorner& d) {
    return crosses(a, b, c, d) || isBetween(a, b, c) || isBetween(a, b, d) || isBetween(c, d, a) || isBetween(c, d, b);
}

bool isInCone(
    const ContourCorner& previous,
    const ContourCorner& corner,
    const ContourCorner& next,
    const ContourCorner& to
) {
    if (isLeftOrOn(previous, corner, next)) {
        return isLeft(corner, to, previous) && isLeft(to, corner, next);
    }
    return !(isLeftOrOn(corner, to, next) && isLeftOrOn(to, corner, previous));
}
} // namespace Nav
