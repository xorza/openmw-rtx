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
// This is an altered version of Detour (github.com/recastnavigation/recastnavigation), and not the original.

#include "graphsearch.hpp"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <span>
#include <vector>

#include <glm/geometric.hpp>
#include <osg/Vec2i>

#include <components/common/math/math.hpp>

#include "graphtile.hpp"
#include "planegeometry.hpp"
#include "searchfilter.hpp"
#include "side.hpp"
#include "tilegraph.hpp"

namespace Nav {
namespace {
/// A little under the length left, so that no rounding makes it more than the way there.
constexpr float sLeastCost = 0.999f;

bool isSamePlace(const glm::vec3& a, const glm::vec3& b) {
    constexpr float slack = 1.0f / 16384;
    return Common::length2(b - a) < slack * slack;
}

/// The places of tiles from the first to the last.
struct Places {
    std::int32_t mFirst = 0;
    std::int32_t mLast = -1;
};

/// Those of `first` to `last` within `reach` of `at`, for tiles `side` wide.
Places getPlacesNear(
    const float at,
    const float reach,
    const float side,
    const std::int32_t first,
    const std::int32_t last
) {
    // Held together before the cast, as either may be past any integer.
    const float low = std::max(std::floor((at - reach) / side), static_cast<float>(first));
    const float high = std::min(std::floor((at + reach) / side), static_cast<float>(last));
    if (low > high) {
        return {};
    }
    return { .mFirst = static_cast<std::int32_t>(low), .mLast = static_cast<std::int32_t>(high) };
}

/// Adds `corner` where the way is not at it already.
void addCorner(std::vector<glm::vec3>& corners, const glm::vec3& corner) {
    if (corners.empty() || !isSamePlace(corners.back(), corner)) {
        corners.push_back(corner);
    }
}

/// One side of what is seen of the way ahead: a place, and which portal it is of.
struct Bend {
    glm::vec3 mPlace;
    std::size_t mPortal = 0;
};
} // namespace

GraphSearch::GraphSearch(const TileGraph& graph, const std::size_t nodesMost)
    : mGraph(graph)
    , mNodes(nodesMost) {}

std::optional<GraphPlace> GraphSearch::findNearest(
    const glm::vec3& place,
    const glm::vec3& reach,
    const SearchFilter& filter
) const {
    if (!Common::isFinite(place) || !Common::isFinite(reach)) {
        return std::nullopt;
    }
    const GraphArea& area = mGraph.getArea();
    const float side = mGraph.getTileSide();
    const Places across = getPlacesNear(place.x, reach.x, side, area.mFirst.x(), area.mLast.x());
    const Places along = getPlacesNear(place.z, reach.z, side, area.mFirst.y(), area.mLast.y());

    std::optional<GraphPlace> nearest;
    float distanceSquared = std::numeric_limits<float>::max();
    for (std::int32_t y = along.mFirst; y <= along.mLast; ++y) {
        for (std::int32_t x = across.mFirst; x <= across.mLast; ++x) {
            const std::optional<std::uint32_t> index = mGraph.findAt({ x, y });
            if (!index.has_value()) {
                continue;
            }
            const std::optional<NearestPolygon> found
                = mGraph.getTile(*index)->findNearest(place, reach, filter.getInclude(), distanceSquared);
            if (found.has_value()) {
                nearest = { .mPolygon = mGraph.getRef(*index, found->mPolygon), .mPlace = found->mPlace };
                distanceSquared = found->mDistanceSquared;
            }
        }
    }
    return nearest;
}

glm::vec3 GraphSearch::getNearestOn(const PolygonRef polygon, const glm::vec3& place) const {
    const PolygonIndices indices = mGraph.getIndices(polygon);
    return mGraph.getTile(indices.mTile)->getNearestOn(indices.mPolygon, place).mPlace;
}

std::uint8_t GraphSearch::getArea(const PolygonRef polygon) const {
    return getPolygon(polygon).mArea;
}

void GraphSearch::findPath(
    const GraphPlace& from,
    const GraphPlace& to,
    const SearchFilter& filter,
    std::vector<PolygonRef>& path
) {
    path.clear();
    if (from.mPolygon == to.mPolygon) {
        path.push_back(from.mPolygon);
        return;
    }
    mNodes.clear();
    SearchNode* const start = mNodes.get(from.mPolygon, 0);
    start->mPlace = from.mPlace;
    start->mTotal = glm::length(to.mPlace - from.mPlace) * sLeastCost;
    mNodes.open(*start);

    const SearchNode* nearest = start;
    float nearestLeft = start->mTotal;
    while (const SearchNode* const best = mNodes.closeNearest()) {
        if (best->mPolygon == to.mPolygon) {
            nearest = best;
            break;
        }
        const PolygonIndices indices = mGraph.getIndices(best->mPolygon);
        const GraphTile& tile = *mGraph.getTile(indices.mTile);
        const GraphPolygon& polygon = tile.getPolygons()[indices.mPolygon];
        const SearchNode* const parent = mNodes.getParent(*best);
        const PolygonRef cameFrom = parent == nullptr ? PolygonRef::None : parent->mPolygon;
        for (std::uint32_t i = polygon.mFirstLink; i != sNoLink; i = tile.getLink(i).mNext) {
            const GraphLink& link = tile.getLink(i);
            if (link.mTo == cameFrom) {
                continue;
            }
            const GraphPolygon& next = getPolygon(link.mTo);
            if (!filter.isOpen(next.mFlags)) {
                continue;
            }
            const float areaCost = filter.getCost(polygon.mArea);
            if (polygon.isConnection()) {
                const glm::vec3& end = tile.getCorner(polygon, link.mEdge);
                if (mNodes.isReached(link.mTo, end, best->getCostTo(end, areaCost), filter.getCost(next.mArea))) {
                    continue;
                }
            }
            const std::uint32_t entry = polygon.isConnection() ? static_cast<std::uint32_t>(best->mPolygon)
                : link.mSide == sNoSide                        ? 0
                                                               : link.mSide / 2;
            SearchNode* const node = mNodes.get(link.mTo, entry);
            if (node == nullptr) {
                continue;
            }
            if (node->mState == SearchNode::State::New) {
                const Portal portal = getPortal(best->mPolygon, link.mTo);
                node->mPlace = (portal.mLeft + portal.mRight) * 0.5f;
            }
            float cost = best->getCostTo(node->mPlace, areaCost);
            const float toGoal = glm::length(to.mPlace - node->mPlace);
            float left = 0;
            if (link.mTo == to.mPolygon) {
                cost += toGoal * filter.getCost(next.mArea);
            } else {
                left = toGoal * sLeastCost;
            }
            const float total = cost + left;
            if (node->mState != SearchNode::State::New && total >= node->mTotal) {
                continue;
            }
            node->mParent = mNodes.getIndex(*best);
            node->mCost = cost;
            node->mTotal = total;
            mNodes.open(*node);
            if (left < nearestLeft) {
                nearestLeft = left;
                nearest = node;
            }
        }
    }

    for (const SearchNode* node = nearest; node != nullptr; node = mNodes.getParent(*node)) {
        path.push_back(node->mPolygon);
    }
    std::ranges::reverse(path);
}

void GraphSearch::findCorners(
    const glm::vec3& from,
    const glm::vec3& to,
    const std::span<const PolygonRef> path,
    std::vector<glm::vec3>& corners
) const {
    assert(!path.empty());
    // The funnel of Lee and Preparata, as Mononen has it: the apex, and how far to either side what is ahead is seen
    // from it.
    const glm::vec3 end = clampTo(path.back(), to);
    Bend apex{ .mPlace = clampTo(path.front(), from) };
    Bend left = apex;
    Bend right = apex;
    corners.assign(1, apex.mPlace);

    /// Goes straight on to `bend`, and over each portal on the way there where the area changes.
    const auto goTo = [&](const Bend& bend) {
        const glm::vec3 start = corners.back();
        for (std::size_t i = apex.mPortal; i < bend.mPortal; ++i) {
            if (getArea(path[i]) == getArea(path[i + 1])) {
                continue;
            }
            const Portal portal = getPortal(path[i], path[i + 1]);
            const std::optional<float> share = getCrossing(start, bend.mPlace, portal.mLeft, portal.mRight);
            if (share.has_value()) {
                addCorner(corners, mix(portal.mLeft, portal.mRight, *share));
            }
        }
        addCorner(corners, bend.mPlace);
    };

    for (std::size_t i = 0; i < path.size(); ++i) {
        const bool isLast = i + 1 == path.size();
        const Portal portal = isLast ? Portal{ .mLeft = end, .mRight = end } : getPortal(path[i], path[i + 1]);
        constexpr float slack = 0.001f;
        if (i == 0 && !isLast
            && getNearestOnSegment(apex.mPlace, portal.mLeft, portal.mRight).mDistanceSquared < slack * slack) {
            continue;
        }
        const Bend* turn = nullptr;
        if (getSignedArea(apex.mPlace, right.mPlace, portal.mRight) <= 0) {
            if (isSamePlace(apex.mPlace, right.mPlace) || getSignedArea(apex.mPlace, left.mPlace, portal.mRight) > 0) {
                right = { .mPlace = portal.mRight, .mPortal = i };
            } else {
                turn = &left;
            }
        }
        if (turn == nullptr && getSignedArea(apex.mPlace, left.mPlace, portal.mLeft) >= 0) {
            if (isSamePlace(apex.mPlace, left.mPlace) || getSignedArea(apex.mPlace, right.mPlace, portal.mLeft) < 0) {
                left = { .mPlace = portal.mLeft, .mPortal = i };
            } else {
                turn = &right;
            }
        }
        if (turn != nullptr) {
            goTo(*turn);
            apex = *turn;
            left = apex;
            right = apex;
            i = apex.mPortal;
        }
    }
    goTo({ .mPlace = end, .mPortal = path.size() - 1 });
}

std::optional<glm::vec3> GraphSearch::raycast(
    const GraphPlace& from,
    const glm::vec3& to,
    const SearchFilter& filter
) const {
    if (!Common::isFinite(to)) {
        return std::nullopt;
    }
    PolygonRef last = PolygonRef::None;
    PolygonRef at = from.mPolygon;
    for (std::size_t i = 0; i < mNodes.getCountMost() && at != PolygonRef::None; ++i) {
        const PolygonIndices indices = mGraph.getIndices(at);
        const GraphTile& tile = *mGraph.getTile(indices.mTile);
        const GraphPolygon& polygon = tile.getPolygons()[indices.mPolygon];
        const std::optional<Exit> exit = findExit(from.mPlace, to, tile.getOutline(polygon).get());
        if (!exit.has_value()) {
            break;
        }
        last = at;
        at = PolygonRef::None;
        if (!exit->mEdge.has_value()) {
            break;
        }
        for (std::uint32_t next = polygon.mFirstLink; next != sNoLink; next = tile.getLink(next).mNext) {
            const GraphLink& link = tile.getLink(next);
            if (link.mEdge != *exit->mEdge || !filter.isOpen(getPolygon(link.mTo).mFlags)) {
                continue;
            }
            if (link.mBegin == 0 && link.mEnd == 255) {
                at = link.mTo;
                break;
            }
            const glm::vec3& a = tile.getCorner(polygon, link.mEdge);
            const glm::vec3& b = tile.getCorner(polygon, (link.mEdge + std::size_t{ 1 }) % polygon.mCorners);
            const auto getAlong = [&](const glm::vec3& place) { return runsAlongZ(link.mSide) ? place.z : place.x; };
            constexpr float part = 1.0f / 255;
            const float one = getAlong(a) + (getAlong(b) - getAlong(a)) * (static_cast<float>(link.mBegin) * part);
            const float other = getAlong(a) + (getAlong(b) - getAlong(a)) * (static_cast<float>(link.mEnd) * part);
            const float crossed = getAlong(from.mPlace) + (getAlong(to) - getAlong(from.mPlace)) * exit->mShare;
            if (crossed >= std::min(one, other) && crossed <= std::max(one, other)) {
                at = link.mTo;
                break;
            }
        }
    }
    return last != PolygonRef::None ? std::optional(getNearestOn(last, to)) : std::nullopt;
}

std::optional<glm::vec3> GraphSearch::findRandomNear(
    const GraphPlace& around,
    const float radius,
    const SearchFilter& filter,
    float (*const random)()
) {
    if (!std::isfinite(radius) || radius < 0) {
        return std::nullopt;
    }
    mNodes.clear();
    SearchNode* const start = mNodes.get(around.mPolygon, 0);
    start->mPlace = around.mPlace;
    mNodes.open(*start);

    PolygonRef drawn = PolygonRef::None;
    float areas = 0;
    while (const SearchNode* const best = mNodes.closeNearest()) {
        const PolygonIndices indices = mGraph.getIndices(best->mPolygon);
        const GraphTile& tile = *mGraph.getTile(indices.mTile);
        const GraphPolygon& polygon = tile.getPolygons()[indices.mPolygon];
        if (!polygon.isConnection()) {
            float area = 0;
            for (std::size_t i = 2; i < polygon.mCorners; ++i) {
                area += getSignedArea(
                    tile.getCorner(polygon, 0), tile.getCorner(polygon, i - 1), tile.getCorner(polygon, i)
                );
            }
            // Each by its share of the ground so far, so that all come out by their share of the whole.
            areas += area;
            if (random() * areas <= area) {
                drawn = best->mPolygon;
            }
        }
        const SearchNode* const parent = mNodes.getParent(*best);
        const PolygonRef cameFrom = parent == nullptr ? PolygonRef::None : parent->mPolygon;
        for (std::uint32_t i = polygon.mFirstLink; i != sNoLink; i = tile.getLink(i).mNext) {
            const PolygonRef to = tile.getLink(i).mTo;
            if (to == cameFrom || !filter.isOpen(getPolygon(to).mFlags)) {
                continue;
            }
            const Portal portal = getPortal(best->mPolygon, to);
            if (getNearestOnSegment(around.mPlace, portal.mLeft, portal.mRight).mDistanceSquared > radius * radius) {
                continue;
            }
            SearchNode* const node = mNodes.get(to, 0);
            if (node == nullptr || node->mState == SearchNode::State::Closed) {
                continue;
            }
            if (node->mState == SearchNode::State::New) {
                node->mPlace = mix(portal.mLeft, portal.mRight, 0.5f);
            }
            const float total = best->mTotal + glm::length(node->mPlace - best->mPlace);
            if (node->mState == SearchNode::State::Open && total >= node->mTotal) {
                continue;
            }
            node->mParent = mNodes.getIndex(*best);
            node->mTotal = total;
            mNodes.open(*node);
        }
    }
    if (drawn == PolygonRef::None) {
        return std::nullopt;
    }
    const PolygonIndices indices = mGraph.getIndices(drawn);
    const GraphOutline outline = mGraph.getTile(indices.mTile)->getOutline(getPolygon(drawn));
    const float a = random();
    const float b = random();
    return getNearestOn(drawn, getPlaceIn(outline.get(), a, b));
}

const GraphPolygon& GraphSearch::getPolygon(const PolygonRef polygon) const {
    const PolygonIndices indices = mGraph.getIndices(polygon);
    return mGraph.getTile(indices.mTile)->getPolygons()[indices.mPolygon];
}

const GraphLink& GraphSearch::getLink(const PolygonRef from, const PolygonRef to) const {
    const PolygonIndices indices = mGraph.getIndices(from);
    const GraphTile& tile = *mGraph.getTile(indices.mTile);
    std::uint32_t link = tile.getPolygons()[indices.mPolygon].mFirstLink;
    while (tile.getLink(link).mTo != to) {
        link = tile.getLink(link).mNext;
        assert(link != sNoLink && "two polygons no link joins");
    }
    return tile.getLink(link);
}

GraphSearch::Portal GraphSearch::getShare(const GraphTile& tile, const GraphPolygon& polygon, const GraphLink& link) {
    const glm::vec3& a = tile.getCorner(polygon, link.mEdge);
    const glm::vec3& b = tile.getCorner(polygon, (link.mEdge + std::size_t{ 1 }) % polygon.mCorners);
    if (link.mBegin == 0 && link.mEnd == 255) {
        return { .mLeft = a, .mRight = b };
    }
    constexpr float part = 1.0f / 255;
    return { .mLeft = mix(a, b, static_cast<float>(link.mBegin) * part),
        .mRight = mix(a, b, static_cast<float>(link.mEnd) * part) };
}

GraphSearch::Portal GraphSearch::getPortal(const PolygonRef from, const PolygonRef to) const {
    const PolygonIndices indices = mGraph.getIndices(from);
    const GraphTile& tile = *mGraph.getTile(indices.mTile);
    const GraphPolygon& polygon = tile.getPolygons()[indices.mPolygon];
    const GraphLink& link = getLink(from, to);
    if (polygon.isConnection()) {
        const glm::vec3& end = tile.getCorner(polygon, link.mEdge);
        return { .mLeft = end, .mRight = end };
    }
    if (const GraphPolygon& past = getPolygon(to); past.isConnection()) {
        const glm::vec3& end = mGraph.getTile(mGraph.getIndices(to).mTile)->getCorner(past, getLink(to, from).mEdge);
        return { .mLeft = end, .mRight = end };
    }
    Portal portal = getShare(tile, polygon, link);
    for (std::uint32_t i = link.mNext; i != sNoLink; i = tile.getLink(i).mNext) {
        if (tile.getLink(i).mTo != to) {
            continue;
        }
        const Portal other = getShare(tile, polygon, tile.getLink(i));
        const glm::vec3 along = tile.getCorner(polygon, (link.mEdge + std::size_t{ 1 }) % polygon.mCorners)
            - tile.getCorner(polygon, link.mEdge);
        if (glm::dot(other.mLeft - portal.mLeft, along) < 0) {
            portal.mLeft = other.mLeft;
        }
        if (glm::dot(other.mRight - portal.mRight, along) > 0) {
            portal.mRight = other.mRight;
        }
    }
    return portal;
}

glm::vec3 GraphSearch::clampTo(const PolygonRef polygon, const glm::vec3& place) const {
    const PolygonIndices indices = mGraph.getIndices(polygon);
    const GraphOutline outline = mGraph.getTile(indices.mTile)->getOutline(getPolygon(polygon));
    const std::span<const glm::vec3> corners = outline.get();
    if (isInside(place, corners)) {
        return place;
    }
    float distanceSquared = std::numeric_limits<float>::max();
    glm::vec3 nearest = corners.front();
    for (std::size_t i = 0; i < corners.size(); ++i) {
        const glm::vec3& next = corners[(i + 1) % corners.size()];
        const NearestOnSegment on = getNearestOnSegment(place, corners[i], next);
        if (on.mDistanceSquared < distanceSquared) {
            distanceSquared = on.mDistanceSquared;
            nearest = mix(corners[i], next, on.mShare);
        }
    }
    return nearest;
}
} // namespace Nav
