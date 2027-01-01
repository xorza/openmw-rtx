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

#include "contours.hpp"

#include <algorithm>
#include <array>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <utility>
#include <vector>

#include <components/debug/debuglog.hpp>

#include "cornergeometry.hpp"
#include "directions.hpp"
#include "fulllayers.hpp"
#include "openfield.hpp"

namespace Nav {
namespace {
/// A corner of a region's edge, column by column, and the side that follows it.
struct EdgeCorner {
    ContourCorner mCorner;

    /// What lies past the side: its region, or nought, and whether its area is another.
    std::uint16_t mRegion = 0;
    bool mIsAnotherArea = false;

    /// Whether more edges between regions meet there than this one.
    bool mIsJunction = false;
};

bool isBorder(const std::uint16_t region) {
    return (region & OpenField::sBorderRegion) != 0;
}

std::uint16_t getBeside(const OpenField& field, const std::size_t place, const std::size_t direction) {
    const std::uint32_t beside = field.mNeighbours[place][direction];
    return beside == OpenField::sNone ? std::uint16_t{ 0 } : field.mRegions[beside];
}

/// The highest floor at the corner after the side `direction`, and what of its regions meets there.
struct CornerFloor {
    std::int32_t mHeight;

    /// Whether the border's regions alone meet there.
    bool mOnBorder;

    /// Whether more edges between regions meet there than the one that goes through.
    bool mIsJunction;
};

CornerFloor getCornerFloor(const OpenField& field, const std::size_t place, const std::size_t direction) {
    // The four columns around the corner, in order.
    std::array<std::uint32_t, 4> around{ static_cast<std::uint32_t>(place), OpenField::sNone, OpenField::sNone,
        OpenField::sNone };
    std::int32_t height = field.mFloors[place];
    const std::size_t next = turn(direction, 1);
    around[1] = field.mNeighbours[place][direction];
    if (around[1] != OpenField::sNone) {
        height = std::max<std::int32_t>(height, field.mFloors[around[1]]);
        around[2] = field.mNeighbours[around[1]][next];
        if (around[2] != OpenField::sNone) {
            height = std::max<std::int32_t>(height, field.mFloors[around[2]]);
        }
    }
    around[3] = field.mNeighbours[place][next];
    if (around[3] != OpenField::sNone) {
        height = std::max<std::int32_t>(height, field.mFloors[around[3]]);
        if (const std::uint32_t corner = field.mNeighbours[around[3]][direction]; corner != OpenField::sNone) {
            around[2] = corner;
            height = std::max<std::int32_t>(height, field.mFloors[corner]);
        }
    }
    const auto getRegion
        = [&](const std::uint32_t at) { return at == OpenField::sNone ? std::uint16_t{ 0 } : field.mRegions[at]; };
    std::int32_t edges = 0;
    for (std::size_t i = 0; i < around.size(); ++i) {
        edges += getRegion(around[i]) != getRegion(around[(i + 1) % around.size()]) ? 1 : 0;
    }
    CornerFloor corner{ .mHeight = height, .mOnBorder = false, .mIsJunction = edges > 2 };
    if (std::ranges::find(around, OpenField::sNone) != around.end()) {
        return corner;
    }

    // Two of the same region of the border in a row, and two of one area inside the tile.
    for (std::size_t i = 0; i < around.size(); ++i) {
        const std::uint32_t a = around[i];
        const std::uint32_t b = around[(i + 1) % 4];
        const std::uint32_t c = around[(i + 2) % 4];
        const std::uint32_t d = around[(i + 3) % 4];
        if (isBorder(field.mRegions[a]) && field.mRegions[a] == field.mRegions[b] && field.mAreas[a] == field.mAreas[b]
            && !isBorder(field.mRegions[c]) && !isBorder(field.mRegions[d]) && field.mAreas[c] == field.mAreas[d]) {
            corner.mOnBorder = std::ranges::all_of(around, [&](const std::uint32_t at) {
                return field.mRegions[at] != 0 || field.mAreas[at] != 0;
            });
            return corner;
        }
    }
    return corner;
}

/// Walks the edge of a region from the first of the sides `edges` has at `place`, and takes each it passes out of them.
void walkEdge(
    const OpenField& field,
    const ContourCorner& from,
    const std::size_t place,
    std::vector<std::uint8_t>& edges,
    std::vector<EdgeCorner>& corners
) {
    std::size_t first = 0;
    while ((edges[place] & (1u << first)) == 0) {
        ++first;
    }
    std::size_t at = place;
    std::size_t facing = first;
    std::int32_t column = from.mColumn;
    std::int32_t row = from.mRow;
    for (std::int32_t step = 1; step < ContourSettings::sStepsMost; ++step) {
        const std::uint32_t beside = field.mNeighbours[at][facing];
        if ((edges[at] & (1u << facing)) != 0) {
            const CornerFloor floor = getCornerFloor(field, at, facing);
            corners.push_back(
                { .mCorner = { .mColumn = column + (facing == 1 || facing == 2 ? 1 : 0),
                      .mHeight = floor.mHeight,
                      .mRow = row + (facing == 0 || facing == 1 ? 1 : 0),
                      .mOnBorder = floor.mOnBorder },
                    .mRegion = getBeside(field, at, facing),
                    .mIsAnotherArea = beside != OpenField::sNone && field.mAreas[beside] != field.mAreas[place],
                    .mIsJunction = floor.mIsJunction }
            );
            edges[at] = static_cast<std::uint8_t>(edges[at] & ~(1u << facing));
            facing = turn(facing, 1);
        } else {
            if (beside == OpenField::sNone) {
                return;
            }
            at = beside;
            column += sAcross[facing];
            row += sDown[facing];
            facing = turn(facing, 3);
        }
        if (at == place && facing == first) {
            return;
        }
    }
}

/// How far `corner` lies from the line `ab`, squared.
float getDistanceSquared(const ContourCorner& corner, const ContourCorner& a, const ContourCorner& b) {
    const auto alongColumn = static_cast<float>(b.mColumn - a.mColumn);
    const auto alongRow = static_cast<float>(b.mRow - a.mRow);
    const auto toColumn = static_cast<float>(corner.mColumn - a.mColumn);
    const auto toRow = static_cast<float>(corner.mRow - a.mRow);
    const float length = alongColumn * alongColumn + alongRow * alongRow;
    float t = alongColumn * toColumn + alongRow * toRow;
    if (length > 0) {
        t /= length;
    }
    t = std::clamp(t, 0.0f, 1.0f);
    const float column = static_cast<float>(a.mColumn) + t * alongColumn - static_cast<float>(corner.mColumn);
    const float row = static_cast<float>(a.mRow) + t * alongRow - static_cast<float>(corner.mRow);
    return column * column + row * row;
}

bool isBefore(const ContourCorner& a, const ContourCorner& b) {
    return a.mColumn < b.mColumn || (a.mColumn == b.mColumn && a.mRow < b.mRow);
}

/// Those a contour begins with: where what lies past the edge changes, or its two furthest corners where it nowhere
/// does. **Every region an edge is of keeps the same ones**, or they draw it in two ways and are not joined: so also
/// one where a third region but touches it, which only the other's edge goes round.
void findFixedCorners(const std::vector<EdgeCorner>& edge, std::vector<std::size_t>& kept) {
    if (std::ranges::any_of(edge, [](const EdgeCorner& corner) { return corner.mRegion != 0; })) {
        for (std::size_t i = 0; i < edge.size(); ++i) {
            const EdgeCorner& next = edge[(i + 1) % edge.size()];
            if (edge[i].mRegion != next.mRegion || edge[i].mIsAnotherArea != next.mIsAnotherArea
                || (edge[i].mRegion != 0 && edge[i].mIsJunction)) {
                kept.push_back(i);
            }
        }
    }
    if (!kept.empty()) {
        return;
    }
    std::size_t first = 0;
    std::size_t last = 0;
    for (std::size_t i = 0; i < edge.size(); ++i) {
        if (isBefore(edge[i].mCorner, edge[first].mCorner)) {
            first = i;
        }
        if (isBefore(edge[last].mCorner, edge[i].mCorner)) {
            last = i;
        }
    }
    kept.push_back(first);
    kept.push_back(last);
}

/// The corner of `edge` between two of a contour that lies furthest from the line between them, where that is further
/// than `errorMost`. Only along what nobody walks or another area: two regions have the edge between them in common.
std::optional<std::size_t> findFurthest(
    const std::vector<EdgeCorner>& edge,
    std::size_t from,
    std::size_t to,
    const float errorMost
) {
    // The same way whichever of two regions it is of, so that both find the same.
    std::size_t step = 1;
    if (!isBefore(edge[from].mCorner, edge[to].mCorner)) {
        step = edge.size() - 1;
        std::swap(from, to);
    }
    std::size_t i = (from + step) % edge.size();
    if (edge[i].mRegion != 0 && !edge[i].mIsAnotherArea) {
        return std::nullopt;
    }
    float most = 0.0f;
    std::optional<std::size_t> furthest;
    for (; i != to; i = (i + step) % edge.size()) {
        const float distance = getDistanceSquared(edge[i].mCorner, edge[from].mCorner, edge[to].mCorner);
        if (distance > most) {
            most = distance;
            furthest = i;
        }
    }
    return most > errorMost * errorMost ? furthest : std::nullopt;
}

/// The corner in the middle of an edge longer than `edgeMost`, where it runs along what nobody walks.
std::optional<std::size_t> findMiddle(
    const std::vector<EdgeCorner>& edge,
    const std::size_t from,
    const std::size_t to,
    const std::int32_t edgeMost
) {
    if (edge[(from + 1) % edge.size()].mRegion != 0) {
        return std::nullopt;
    }
    const ContourCorner& a = edge[from].mCorner;
    const ContourCorner& b = edge[to].mCorner;
    const std::int32_t across = b.mColumn - a.mColumn;
    const std::int32_t down = b.mRow - a.mRow;
    if (across * across + down * down <= edgeMost * edgeMost) {
        return std::nullopt;
    }
    const std::size_t count = to < from ? to + edge.size() - from : to - from;
    if (count <= 1) {
        return std::nullopt;
    }
    return (from + (isBefore(a, b) ? count : count + 1) / 2) % edge.size();
}

/// Which corners of `edge` make a contour as near to it as `settings` say.
void simplify(const std::vector<EdgeCorner>& edge, const ContourSettings& settings, std::vector<std::size_t>& kept) {
    kept.clear();
    findFixedCorners(edge, kept);
    for (std::size_t i = 0; i < kept.size();) {
        const auto added = findFurthest(edge, kept[i], kept[getNext(i, kept.size())], settings.mErrorMost);
        if (added.has_value()) {
            kept.insert(kept.begin() + static_cast<std::ptrdiff_t>(i) + 1, *added);
        } else {
            ++i;
        }
    }
    if (settings.mEdgeMost <= 0) {
        return;
    }
    for (std::size_t i = 0; i < kept.size();) {
        const auto added = findMiddle(edge, kept[i], kept[getNext(i, kept.size())], settings.mEdgeMost);
        if (added.has_value()) {
            kept.insert(kept.begin() + static_cast<std::ptrdiff_t>(i) + 1, *added);
        } else {
            ++i;
        }
    }
}

/// Whether corners go around the other way, as those around a hole do.
template <class Corners, class Projection>
bool isHole(const Corners& corners, const Projection getCorner) {
    std::int64_t twiceArea = 0;
    for (std::size_t i = 0; i < corners.size(); ++i) {
        const ContourCorner& corner = std::invoke(getCorner, corners[i]);
        const ContourCorner& previous = std::invoke(getCorner, corners[getPrevious(i, corners.size())]);
        twiceArea += corner.mColumn * previous.mRow - previous.mColumn * corner.mRow;
    }
    return twiceArea < 0;
}

/// Takes out of the corners from `first` on each stretch that runs out and straight back, and holds no ground.
void dropSpurs(std::vector<ContourCorner>& corners, const std::size_t first) {
    for (std::size_t i = 0; i < corners.size() - first;) {
        const std::size_t count = corners.size() - first;
        const std::size_t next = getNext(i, count);
        if (count < 3 || !isSamePlace(corners[first + getPrevious(i, count)], corners[first + next])) {
            ++i;
            continue;
        }
        corners.erase(corners.begin() + static_cast<std::ptrdiff_t>(first + std::max(i, next)));
        corners.erase(corners.begin() + static_cast<std::ptrdiff_t>(first + std::min(i, next)));
        // What it ran out from may be the end of a longer one.
        i = 0;
    }
}

/// Adds the corners `kept` of `edge` as a contour, where at least three of them stand apart. A hole is told by its
/// edge, as what is kept of a thin one may have no area, and there is no hole left in that.
void addContour(
    const std::vector<EdgeCorner>& edge,
    const std::vector<std::size_t>& kept,
    const std::int32_t border,
    Contour contour,
    Contours& into
) {
    std::vector<ContourCorner>& corners = into.mCorners;
    contour.mFirst = corners.size();
    for (const std::size_t i : kept) {
        ContourCorner corner = edge[i].mCorner;
        corner.mColumn -= border;
        corner.mRow -= border;
        corners.push_back(corner);
    }
    for (std::size_t i = contour.mFirst; i < corners.size(); ++i) {
        const std::size_t next = i + 1 < corners.size() ? i + 1 : contour.mFirst;
        if (isSamePlace(corners[i], corners[next])) {
            corners.erase(corners.begin() + static_cast<std::ptrdiff_t>(i));
        }
    }
    dropSpurs(corners, contour.mFirst);
    contour.mCount = corners.size() - contour.mFirst;
    contour.mIsHole = isHole(edge, &EdgeCorner::mCorner);
    if (contour.mCount < 3 || (contour.mIsHole && !isHole(into.getCorners(contour), std::identity{}))) {
        corners.resize(contour.mFirst);
        return;
    }
    into.mContours.push_back(contour);
}

struct Hole {
    std::size_t mContour = 0;

    /// Which of its corners is its first from the left.
    std::size_t mCorner = 0;
    ContourCorner mFirst;
};

Hole makeHole(const Contours& contours, const std::size_t contour) {
    const auto corners = contours.getCorners(contours.mContours[contour]);
    const auto first = std::ranges::min_element(corners, isBefore);
    return { .mContour = contour, .mCorner = static_cast<std::size_t>(first - corners.begin()), .mFirst = *first };
}

/// Whether `ab` touches an edge of the contour that has no end in common with it.
bool isCrossed(const ContourCorner& a, const ContourCorner& b, const std::span<const ContourCorner> corners) {
    for (std::size_t i = 0; i < corners.size(); ++i) {
        const ContourCorner& c = corners[i];
        const ContourCorner& d = corners[getNext(i, corners.size())];
        if (!isSamePlace(a, c) && !isSamePlace(b, c) && !isSamePlace(a, d) && !isSamePlace(b, d)
            && touches(a, b, c, d)) {
            return true;
        }
    }
    return false;
}

/// A corner of an outline a hole may be cut to, and how far it lies, squared.
struct Diagonal {
    std::size_t mCorner = 0;
    std::int32_t mLength = 0;
};

/// Where an outline is cut open to take in a hole.
struct Bridge {
    std::size_t mOutline;
    std::size_t mHole;
};

/// The shortest way from the outline to the first of the hole's corners that has one clear of the outline and of the
/// holes from `index` on.
std::optional<Bridge> findBridge(
    const Contours& contours,
    const Contour& outline,
    const std::vector<Hole>& holes,
    const std::size_t index,
    std::vector<Diagonal>& diagonals
) {
    const auto around = contours.getCorners(outline);
    const auto hole = contours.getCorners(contours.mContours[holes[index].mContour]);
    std::size_t from = holes[index].mCorner;
    for (std::size_t tried = 0; tried < hole.size(); ++tried, from = getNext(from, hole.size())) {
        diagonals.clear();
        for (std::size_t i = 0; i < around.size(); ++i) {
            if (isInCone(
                    around[getPrevious(i, around.size())], around[i], around[getNext(i, around.size())], hole[from]
                )) {
                const std::int32_t across = around[i].mColumn - hole[from].mColumn;
                const std::int32_t down = around[i].mRow - hole[from].mRow;
                diagonals.push_back({ .mCorner = i, .mLength = across * across + down * down });
            }
        }
        std::ranges::stable_sort(diagonals, {}, &Diagonal::mLength);
        for (const Diagonal& diagonal : diagonals) {
            bool crossed = isCrossed(around[diagonal.mCorner], hole[from], around);
            for (std::size_t i = index; i < holes.size() && !crossed; ++i) {
                const auto other = contours.getCorners(contours.mContours[holes[i].mContour]);
                crossed = isCrossed(around[diagonal.mCorner], hole[from], other);
            }
            if (!crossed) {
                return Bridge{ .mOutline = diagonal.mCorner, .mHole = from };
            }
        }
    }
    return std::nullopt;
}

/// Adds the corners of `contour` from `first` around to it again.
void appendAround(Contours& contours, const Contour& contour, const std::size_t first) {
    for (std::size_t i = 0; i <= contour.mCount; ++i) {
        const ContourCorner corner = contours.mCorners[contour.mFirst + (first + i) % contour.mCount];
        contours.mCorners.push_back(corner);
    }
}

/// Makes the holes of a region part of its outline, from the left to the right.
void joinHoles(Contours& contours, const std::size_t outlineAt, std::vector<Hole>& holes) {
    std::ranges::stable_sort(holes, isBefore, &Hole::mFirst);

    std::vector<Diagonal> diagonals;
    for (std::size_t i = 0; i < holes.size(); ++i) {
        Contour& outline = contours.mContours[outlineAt];
        Contour& hole = contours.mContours[holes[i].mContour];
        const std::optional<Bridge> bridge = findBridge(contours, outline, holes, i, diagonals);
        if (!bridge.has_value()) {
            Log(Debug::Verbose) << "No way leads from the outline of region " << outline.mRegion << " to a hole in it";
            continue;
        }
        const std::size_t first = contours.mCorners.size();
        appendAround(contours, outline, bridge->mOutline);
        appendAround(contours, hole, bridge->mHole);
        outline.mFirst = first;
        outline.mCount = contours.mCorners.size() - first;
        hole.mCount = 0;
    }
}

/// Makes each hole part of the outline of its region.
void joinHoles(Contours& contours, const std::uint16_t lastRegion) {
    struct Region {
        std::optional<std::size_t> mOutline;
        std::vector<Hole> mHoles;
    };

    if (std::ranges::none_of(contours.mContours, &Contour::mIsHole)) {
        return;
    }
    std::vector<Region> regions(std::size_t{ lastRegion } + 1);
    for (std::size_t i = 0; i < contours.mContours.size(); ++i) {
        const std::uint16_t id = contours.mContours[i].mRegion;
        Region& region = regions[id];
        if (contours.mContours[i].mIsHole) {
            region.mHoles.push_back(makeHole(contours, i));
            continue;
        }
        if (region.mOutline.has_value()) {
            Log(Debug::Warning) << "Region " << id << " has more than one outline";
        }
        region.mOutline = i;
    }
    for (std::size_t id = 0; id < regions.size(); ++id) {
        Region& region = regions[id];
        if (region.mHoles.empty()) {
            continue;
        }
        if (region.mOutline.has_value()) {
            joinHoles(contours, *region.mOutline, region.mHoles);
        } else {
            Log(Debug::Warning) << "Region " << id << " has holes and no outline";
        }
    }
}

void markEdges(OpenField& field) {
    for (std::size_t place = 0; place < field.getCount(); ++place) {
        if (field.mEdges[place] == 0) {
            continue;
        }
        const std::uint16_t region = field.mRegions[place];
        if (region == 0 || isBorder(region)) {
            continue;
        }
        std::uint8_t sides = OpenField::sCheckSides;
        for (std::size_t direction = 0; direction < sDirections; ++direction) {
            if (getBeside(field, place, direction) != region) {
                sides = static_cast<std::uint8_t>(sides | (1u << direction));
                if (field.mNeighbours[place][direction] != OpenField::sNone) {
                    sides |= OpenField::sHasExit;
                }
            }
        }
        field.mEdges[place] = sides;
    }
}
} // namespace

Contours traceContours(OpenField& field, const ContourSettings& settings) {
    assert(field.mRegions.size() == field.getCount());
    assert(field.mEdges.size() == field.getCount());
    Contours contours;
    contours.mAcross = field.mShape.mAcross - 2 * field.mShape.mBorder;
    contours.mRows = field.mShape.mRows - 2 * field.mShape.mBorder;
    contours.mBorder = field.mShape.mBorder;

    markEdges(field);
    auto& edges = field.mEdges;
    std::vector<EdgeCorner> edge;
    std::vector<std::size_t> kept;
    // Only the first side of an outline needs its column. Walking it clears every other side.
    for (std::size_t place = 0; place < edges.size(); ++place) {
        const auto sides = static_cast<std::uint8_t>(edges[place] & OpenField::sSides);
        if (sides == 0 || sides == OpenField::sSides) {
            edges[place] = static_cast<std::uint8_t>(edges[place] & ~OpenField::sSides);
            continue;
        }
        const auto end = std::ranges::upper_bound(field.mColumns, place);
        const auto at = static_cast<std::size_t>(end - field.mColumns.begin() - 1);
        const auto across = static_cast<std::size_t>(field.mShape.mAcross);
        const auto column = static_cast<std::int32_t>(at % across);
        const auto row = static_cast<std::int32_t>(at / across);
        edge.clear();
        walkEdge(field, { .mColumn = column, .mRow = row }, place, edges, edge);
        simplify(edge, settings, kept);
        addContour(
            edge, kept, field.mShape.mBorder, { .mRegion = field.mRegions[place], .mArea = field.mAreas[place] },
            contours
        );
    }
    joinHoles(contours, field.mLastRegion);
    return contours;
}

Contours traceContours(const FullLayers& layers) {
    const FieldShape& shape = layers.mShape;
    Contours contours;
    contours.mAcross = shape.mAcross - 2 * shape.mBorder;
    contours.mRows = shape.mRows - 2 * shape.mBorder;
    contours.mBorder = shape.mBorder;
    contours.mContours.reserve(layers.getLayerCount());
    contours.mCorners.reserve(4 * layers.getLayerCount());
    for (std::size_t layer = 0; layer < layers.getLayerCount(); ++layer) {
        const auto add = [&](const std::int32_t x, const std::int32_t y) {
            const std::int32_t column = x + shape.mBorder;
            const std::int32_t row = y + shape.mBorder;
            const auto high = std::max(
                { layers.getFloor(column, row, layer), layers.getFloor(column - 1, row, layer),
                    layers.getFloor(column, row - 1, layer), layers.getFloor(column - 1, row - 1, layer) }
            );
            contours.mCorners.push_back({ .mColumn = x, .mHeight = high, .mRow = y });
        };
        contours.mContours.push_back(
            { .mRegion = static_cast<std::uint16_t>(layer + 1),
                .mArea = layers.getArea(layer),
                .mFirst = contours.mCorners.size(),
                .mCount = 4 }
        );
        add(0, contours.mRows);
        add(contours.mAcross, contours.mRows);
        add(contours.mAcross, 0);
        add(0, 0);
    }
    return contours;
}
} // namespace Nav
