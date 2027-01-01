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

#include "graphtile.hpp"

#include <algorithm>
#include <array>
#include <cassert>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <functional>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <tuple>
#include <type_traits>
#include <utility>
#include <vector>

#include <components/common/math/math.hpp>
#include <components/nav/types/voxelcorner.hpp>

#include "planegeometry.hpp"

namespace Nav {
namespace {
constexpr std::size_t sSourcePolygonSize = 2 * GraphPolygon::sCornersMost;
constexpr std::uint16_t sNoVertex = 0xffff;

/// As far as the cells of a tile's tree are counted: past any tile that is built, and short of what 32 bits hold.
constexpr float sCellMost = 0x1p30f;

/// What `count` of `T` take of a block: each takes whole words, so any may follow any.
template <class T>
constexpr std::size_t getSize(const std::size_t count) {
    static_assert(alignof(T) <= 4 && sizeof(T) % 4 == 0);
    static_assert(std::is_trivially_copyable_v<T> && std::is_trivially_destructible_v<T>);
    return count * sizeof(T);
}

/// Makes the next `count` things of a block, and moves `at` past them.
template <class T>
std::span<T> take(std::byte*& at, const std::size_t count) {
    // The block is the memory these are made in.
    T* const first = reinterpret_cast<T*>(at);
    std::uninitialized_value_construct_n(first, count);
    at += getSize<T>(count);
    return { first, count };
}

std::size_t countCorners(const std::span<const std::uint16_t> polygon) {
    const auto corners = polygon.first(GraphPolygon::sCornersMost);
    return static_cast<std::size_t>(std::ranges::find(corners, sNoVertex) - corners.begin());
}

std::uint16_t getPast(const std::uint16_t source) {
    if (source == GraphPolygon::sWall || (source & GraphPolygon::sBorder) == 0) {
        return source;
    }
    constexpr std::array<std::uint8_t, 4> sides{ 2, 1, 0, 3 };
    return GraphPolygon::sBorder | sides[source & 3];
}

std::array<std::int32_t, 3> toCells(const glm::vec3& fromCorner, const float cellsPerUnit) {
    const auto toCell = [&](const float value) {
        return static_cast<std::int32_t>(std::clamp(value * cellsPerUnit, 0.0f, sCellMost));
    };
    return { toCell(fromCorner.x), toCell(fromCorner.y), toCell(fromCorner.z) };
}

glm::vec3 getLeast(const glm::vec3& a, const glm::vec3& b) {
    return { std::min(a.x, b.x), std::min(a.y, b.y), std::min(a.z, b.z) };
}

glm::vec3 getMost(const glm::vec3& a, const glm::vec3& b) {
    return { std::max(a.x, b.x), std::max(a.y, b.y), std::max(a.z, b.z) };
}

/// Writes the tree over `leaves` from `nodes[next]` on, halving them along the longest side of their box.
void addNodes(const std::span<GraphTreeNode> leaves, const std::span<GraphTreeNode> nodes, std::size_t& next) {
    GraphTreeNode& node = nodes[next];
    const std::size_t first = next++;
    if (leaves.size() == 1) {
        node = leaves.front();
        return;
    }
    node = leaves.front();
    for (const GraphTreeNode& leaf : leaves) {
        for (std::size_t axis = 0; axis < 3; ++axis) {
            node.mMin[axis] = std::min(node.mMin[axis], leaf.mMin[axis]);
            node.mMax[axis] = std::max(node.mMax[axis], leaf.mMax[axis]);
        }
    }
    std::size_t longest = 0;
    for (std::size_t axis = 1; axis < 3; ++axis) {
        if (node.mMax[axis] - node.mMin[axis] > node.mMax[longest] - node.mMin[longest]) {
            longest = axis;
        }
    }
    // By the polygon where they begin alike, so that every sort there is makes one tree of them.
    std::ranges::sort(leaves, {}, [&](const GraphTreeNode& leaf) {
        return std::tuple(leaf.mMin[longest], leaf.mPolygon);
    });
    addNodes(leaves.first(leaves.size() / 2), nodes, next);
    addNodes(leaves.subspan(leaves.size() / 2), nodes, next);
    node.mPolygon = -static_cast<std::int32_t>(next - first);
}

/// The box asked for, in cells as a node's. Below a tile's own it lies past every node, not at the first of them.
struct AskedBox {
    std::array<std::int32_t, 3> mMin{};
    std::array<std::int32_t, 3> mMax{};

    AskedBox(const glm::vec3& low, const glm::vec3& high, const float cellsPerUnit) {
        // Rounded out, to two cells.
        const auto toCell = [&](const float value) {
            return static_cast<std::int32_t>(std::floor(std::clamp(value * cellsPerUnit, -4.0f, sCellMost)));
        };
        for (std::int32_t axis = 0; axis < 3; ++axis) {
            mMin[static_cast<std::size_t>(axis)] = toCell(low[axis]) & ~1;
            mMax[static_cast<std::size_t>(axis)] = (toCell(high[axis]) + 1) | 1;
        }
    }

    bool meets(const GraphTreeNode& node) const {
        for (std::size_t axis = 0; axis < 3; ++axis) {
            if (mMin[axis] > node.mMax[axis] || mMax[axis] < node.mMin[axis]) {
                return false;
            }
        }
        return true;
    }
};

/// The polygon of the next leaf from `at` on that `asked` meets, with `at` moved past it.
std::optional<std::uint32_t> takeNextMet(
    const std::span<const GraphTreeNode> tree,
    const AskedBox& asked,
    std::size_t& at
) {
    while (at < tree.size()) {
        const GraphTreeNode& node = tree[at];
        const bool isLeaf = node.mPolygon >= 0;
        const bool isMet = asked.meets(node);
        at += isMet || isLeaf ? 1 : static_cast<std::size_t>(-node.mPolygon);
        if (isMet && isLeaf) {
            return static_cast<std::uint32_t>(node.mPolygon);
        }
    }
    return std::nullopt;
}
} // namespace

GraphTile::GraphTile(const GraphTileSource& source)
    : mPlace(source.mPlace)
    , mMin(source.mMin)
    , mMax(source.mMax)
    , mCellsPerUnit(1 / source.mCellSize)
    , mClimb(source.mClimb)
    , mLinkReach(source.mLinkReach) {
    const std::size_t ground = source.mAreas.size();
    const std::size_t connections = source.mConnections.size();
    const std::size_t vertices = source.mVertices.size() + 2 * connections;
    const std::size_t detailVertices = source.mDetailVertices.size() / 3;
    const std::size_t triangles = source.mDetailTriangles.size() / sizeof(GraphTriangle);
    const std::size_t nodes = 2 * ground - 1;
    assert(ground > 0);
    assert(vertices <= sNoVertex);
    assert(detailVertices <= std::numeric_limits<std::uint16_t>::max());

    mBlock = std::make_unique_for_overwrite<std::byte[]>(
        getSize<glm::vec3>(vertices + detailVertices) + getSize<GraphPolygon>(ground + connections)
        + getSize<GraphDetail>(ground) + getSize<GraphTriangle>(triangles) + getSize<GraphTreeNode>(nodes)
        + getSize<GraphConnection>(connections)
    );
    std::byte* at = mBlock.get();
    mVertices = take<glm::vec3>(at, vertices);
    mPolygons = take<GraphPolygon>(at, ground + connections);
    mDetails = take<GraphDetail>(at, ground);
    mDetailVertices = take<glm::vec3>(at, detailVertices);
    mTriangles = take<GraphTriangle>(at, triangles);
    mTree = take<GraphTreeNode>(at, nodes);
    mConnections = take<GraphConnection>(at, connections);

    mLinks.reserve(guessLinks(source));
    copyPolygons(source);
    copyDetails(source);
}

std::size_t GraphTile::guessLinks(const GraphTileSource& source) {
    std::size_t count = 0;
    for (std::size_t i = 0; i < source.mAreas.size(); ++i) {
        const auto polygon = source.mPolygons.subspan(i * sSourcePolygonSize, sSourcePolygonSize);
        const std::size_t corners = countCorners(polygon);
        for (const std::uint16_t past : polygon.subspan(GraphPolygon::sCornersMost, corners)) {
            if (past != GraphPolygon::sWall) {
                count += (past & GraphPolygon::sBorder) != 0 ? 2 : 1;
            }
        }
    }
    // One to each end, and one back from where it starts.
    return count + 3 * source.mConnections.size();
}

void GraphTile::copyPolygons(const GraphTileSource& source) {
    const std::size_t ground = source.mAreas.size();
    const std::size_t vertices = source.mVertices.size();
    for (std::size_t i = 0; i < vertices; ++i) {
        const VoxelCorner& vertex = source.mVertices[i];
        mVertices[i] = glm::vec3(
            mMin.x + static_cast<float>(vertex.mColumn) * source.mCellSize,
            mMin.y + static_cast<float>(vertex.mHeight) * source.mCellHeight,
            mMin.z + static_cast<float>(vertex.mRow) * source.mCellSize
        );
    }
    for (std::size_t i = 0; i < ground; ++i) {
        const auto from = source.mPolygons.subspan(i * sSourcePolygonSize, sSourcePolygonSize);
        GraphPolygon& polygon = mPolygons[i];
        polygon.mCorners = static_cast<std::uint8_t>(countCorners(from));
        polygon.mArea = source.mAreas[i];
        polygon.mFlags = getFlags(static_cast<AreaType>(polygon.mArea));
        for (std::size_t j = 0; j < polygon.mCorners; ++j) {
            polygon.mVertices[j] = from[j];
            polygon.mPast[j] = getPast(from[GraphPolygon::sCornersMost + j]);
        }
    }
    std::ranges::copy(source.mConnections, mConnections.begin());
    for (std::size_t i = 0; i < mConnections.size(); ++i) {
        const std::size_t vertex = vertices + 2 * i;
        mVertices[vertex] = mConnections[i].mStart;
        mVertices[vertex + 1] = mConnections[i].mEnd;
        GraphPolygon& polygon = mPolygons[ground + i];
        polygon.mCorners = 2;
        polygon.mArea = mConnections[i].mArea;
        polygon.mFlags = getFlags(mConnections[i].mArea);
        polygon.mVertices[0] = static_cast<std::uint16_t>(vertex);
        polygon.mVertices[1] = static_cast<std::uint16_t>(vertex + 1);
    }
}

void GraphTile::copyDetails(const GraphTileSource& source) {
    std::vector<GraphTreeNode> leaves(mDetails.size());
    const glm::vec3 scale(source.mCellSize, source.mCellHeight, source.mCellSize);
    const glm::vec3 origin(mMin.x, 0.0f, mMin.z);
    std::size_t nextVertex = 0;
    std::uint32_t nextTriangle = 0;
    for (std::size_t i = 0; i < mDetails.size(); ++i) {
        const auto [extra, triangles] = source.mDetails[i];
        mDetails[i] = { .mFirstTriangle = nextTriangle,
            .mFirstVertex = static_cast<std::uint16_t>(nextVertex),
            .mTriangles = triangles };
        nextTriangle += triangles;

        // Detail bounds use the field's rounded origin and stand one voxel above the polygon corners.
        // Scale the extrema only, keeping the two translations in their original order.
        constexpr float most = std::numeric_limits<float>::max();
        glm::vec3 min(most, most, most);
        glm::vec3 max(-most, -most, -most);
        const GraphPolygon& polygon = mPolygons[i];
        for (std::size_t j = 0; j < polygon.mCorners; ++j) {
            const VoxelCorner& from = source.mVertices[polygon.mVertices[j]];
            const glm::vec3 voxel(from.mColumn, from.mHeight, from.mRow);
            min = getLeast(min, voxel);
            max = getMost(max, voxel);
        }
        min = (min * scale + source.mDetailOrigin) + origin;
        max = (max * scale + source.mDetailOrigin) + origin;
        for (std::size_t j = 0; j < extra; ++j) {
            const auto from = source.mDetailVertices.subspan(3 * nextVertex, 3);
            const glm::vec3 vertex(from[0] + mMin.x, from[1], from[2] + mMin.z);
            mDetailVertices[nextVertex++] = vertex;
            min = getLeast(min, vertex);
            max = getMost(max, vertex);
        }
        leaves[i] = { .mMin = toCells(min - mMin, mCellsPerUnit),
            .mMax = toCells(max - mMin, mCellsPerUnit),
            .mPolygon = static_cast<std::int32_t>(i) };
    }
    assert(nextVertex == mDetailVertices.size());
    assert(nextTriangle == mTriangles.size());
    for (std::size_t i = 0; i < mTriangles.size(); ++i) {
        const auto from = source.mDetailTriangles.subspan(4 * i, 4);
        mTriangles[i] = { .mCorners{ from[0], from[1], from[2] }, .mEdges = from[3] };
    }
    std::size_t next = 0;
    addNodes(leaves, mTree, next);
    assert(next == mTree.size());
}

std::span<const GraphTriangle> GraphTile::getTriangles(const std::uint32_t polygon) const {
    return mTriangles.subspan(mDetails[polygon].mFirstTriangle, mDetails[polygon].mTriangles);
}

const glm::vec3& GraphTile::getCorner(
    const std::uint32_t polygon,
    const GraphTriangle& triangle,
    const std::size_t corner
) const {
    const std::size_t vertex = triangle.mCorners[corner];
    const std::size_t corners = mPolygons[polygon].mCorners;
    return vertex < corners ? getCorner(mPolygons[polygon], vertex)
                            : mDetailVertices[mDetails[polygon].mFirstVertex + vertex - corners];
}

GraphOutline GraphTile::getOutline(const GraphPolygon& polygon) const {
    GraphOutline outline{ .mPlaces{}, .mCount = polygon.mCorners };
    for (std::size_t i = 0; i < outline.mCount; ++i) {
        outline.mPlaces[i] = getCorner(polygon, i);
    }
    return outline;
}

PlaceOnPolygon GraphTile::getNearestOn(const std::uint32_t polygon, const glm::vec3& place) const {
    const GraphPolygon& on = mPolygons[polygon];
    if (on.isConnection()) {
        const glm::vec3& start = getCorner(on, 0);
        const glm::vec3& end = getCorner(on, 1);
        return { .mPlace = mix(start, end, getNearestOnSegment(place, start, end).mShare), .mIsOver = false };
    }
    if (const std::optional<float> height = getHeightOn(polygon, place)) {
        return { .mPlace = glm::vec3(place.x, *height, place.z), .mIsOver = true };
    }
    return { .mPlace = getNearestOnEdges(polygon, place, Edges::Outline), .mIsOver = false };
}

std::optional<float> GraphTile::getHeightOn(const std::uint32_t polygon, const glm::vec3& place) const {
    if (!isInside(place, getOutline(mPolygons[polygon]).get())) {
        return std::nullopt;
    }
    for (const GraphTriangle& triangle : getTriangles(polygon)) {
        const std::optional<float> height = getHeight(
            place, getCorner(polygon, triangle, 0), getCorner(polygon, triangle, 1), getCorner(polygon, triangle, 2)
        );
        if (height.has_value()) {
            return height;
        }
    }
    // Between the triangles by a rounding, or they are too thin to say.
    return getNearestOnEdges(polygon, place, Edges::All).y;
}

glm::vec3 GraphTile::getNearestOnEdges(const std::uint32_t polygon, const glm::vec3& place, const Edges edges) const {
    float nearest = std::numeric_limits<float>::max();
    std::optional<glm::vec3> found;
    const auto look = [&](const glm::vec3& a, const glm::vec3& b) {
        const NearestOnSegment on = getNearestOnSegment(place, a, b);
        if (on.mDistanceSquared < nearest) {
            nearest = on.mDistanceSquared;
            found = mix(a, b, on.mShare);
        }
    };
    for (const GraphTriangle& triangle : getTriangles(polygon)) {
        for (std::size_t i = 0, j = 2; i < 3; j = i++) {
            // One inside is two triangles', and looked at once.
            const bool isLooked
                = triangle.isOutline(j) || (edges == Edges::All && triangle.mCorners[j] >= triangle.mCorners[i]);
            if (isLooked) {
                look(getCorner(polygon, triangle, j), getCorner(polygon, triangle, i));
            }
        }
    }
    if (!found.has_value()) {
        // A polygon that could not be cut into triangles has its outline alone.
        const GraphOutline outline = getOutline(mPolygons[polygon]);
        found = outline.mPlaces.front();
        for (std::size_t i = 0, j = outline.mCount - 1; i < outline.mCount; j = i++) {
            look(outline.mPlaces[j], outline.mPlaces[i]);
        }
    }
    return *found;
}

std::optional<NearestPolygon> GraphTile::findNearest(
    const glm::vec3& place,
    const glm::vec3& reach,
    const Flags include,
    const float distanceSquaredMost
) const {
    const AskedBox asked(place - reach - mMin, place + reach - mMin, mCellsPerUnit);
    std::optional<NearestPolygon> nearest;
    float distanceSquared = distanceSquaredMost;
    std::size_t at = 0;
    while (const std::optional<std::uint32_t> polygon = takeNextMet(mTree, asked, at)) {
        if ((mPolygons[*polygon].mFlags & include) == 0) {
            continue;
        }
        const NearestPolygon found = measure(*polygon, place);
        if (found.mDistanceSquared < distanceSquared) {
            distanceSquared = found.mDistanceSquared;
            nearest = found;
        }
    }
    return nearest;
}

void GraphTile::findWithin(const glm::vec3& place, const glm::vec3& reach, std::vector<NearestPolygon>& found) const {
    found.clear();
    const AskedBox asked(place - reach - mMin, place + reach - mMin, mCellsPerUnit);
    std::size_t at = 0;
    while (const std::optional<std::uint32_t> polygon = takeNextMet(mTree, asked, at)) {
        found.push_back(measure(*polygon, place));
    }
}

NearestPolygon GraphTile::measure(const std::uint32_t polygon, const glm::vec3& place) const {
    const PlaceOnPolygon on = getNearestOn(polygon, place);
    const glm::vec3 way = place - on.mPlace;
    const float step = std::max(0.0f, std::abs(way.y) - mClimb);
    return {
        .mPolygon = polygon, .mPlace = on.mPlace, .mDistanceSquared = on.mIsOver ? step * step : Common::length2(way)
    };
}

void GraphTile::setLandings(std::vector<GraphLanding> landings) {
    assert(std::ranges::adjacent_find(landings, std::ranges::greater_equal{}, &GraphLanding::getKey) == landings.end());
    mLandings = std::move(landings);
}

const GraphLanding* GraphTile::findLanding(const glm::vec3& end, const glm::vec3& other, const AreaType area) const {
    const auto key = GraphLanding{ .mEnd = end, .mOther = other, .mArea = area }.getKey();
    const auto found = std::ranges::lower_bound(mLandings, key, {}, &GraphLanding::getKey);
    return found != mLandings.end() && found->getKey() == key ? &*found : nullptr;
}

void GraphTile::addLink(const std::uint32_t polygon, const GraphLink& link) {
    std::uint32_t index = mFreeLink;
    if (index == sNoLink) {
        index = static_cast<std::uint32_t>(mLinks.size());
        mLinks.push_back(link);
    } else {
        mFreeLink = mLinks[index].mNext;
        mLinks[index] = link;
    }
    mLinks[index].mNext = mPolygons[polygon].mFirstLink;
    mPolygons[polygon].mFirstLink = index;
}

void GraphTile::removeLinks(const PolygonRef first, const PolygonRef last) {
    for (std::uint32_t i = 0; i < mPolygons.size(); ++i) {
        removeLinks(i, first, last);
    }
}

void GraphTile::removeLinks(const std::uint32_t polygon, const PolygonRef first, const PolygonRef last) {
    std::uint32_t* at = &mPolygons[polygon].mFirstLink;
    while (*at != sNoLink) {
        GraphLink& link = mLinks[*at];
        if (link.mTo < first || link.mTo > last) {
            at = &link.mNext;
            continue;
        }
        const std::uint32_t index = *at;
        *at = link.mNext;
        link.mNext = mFreeLink;
        mFreeLink = index;
    }
}
} // namespace Nav
