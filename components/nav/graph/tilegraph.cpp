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

#include "tilegraph.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cassert>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <span>
#include <type_traits>
#include <utility>

#include <glm/vec2.hpp>

namespace Nav {
namespace {
/// How far apart two borders may lie, and how little two edges on them may share.
constexpr float sBorderSlack = 0.01f;

/// An edge on a border as seen along it: how far along each end is, the lesser first, and how high.
struct BorderEdge {
    glm::vec2 mLow;
    glm::vec2 mHigh;
};

/// How many bits tell `values` apart.
std::uint32_t countBits(const std::int32_t values) {
    return static_cast<std::uint32_t>(std::bit_width(static_cast<std::uint32_t>(std::max(values, 1)) - 1));
}

float getAlong(const glm::vec3& place, const std::uint8_t side) {
    return runsAlongZ(side) ? place.z : place.x;
}

float getAcross(const glm::vec3& place, const std::uint8_t side) {
    return runsAlongZ(side) ? place.x : place.z;
}

BorderEdge makeBorderEdge(const glm::vec3& a, const glm::vec3& b, const std::uint8_t side) {
    const glm::vec2 one(getAlong(a, side), a.y);
    const glm::vec2 other(getAlong(b, side), b.y);
    return one.x < other.x ? BorderEdge{ .mLow = one, .mHigh = other } : BorderEdge{ .mLow = other, .mHigh = one };
}

/// Whether a walker steps from one to the other somewhere, which it does over a height of `climb`.
bool meet(const BorderEdge& a, const BorderEdge& b, const float climb) {
    const float begin = std::max(a.mLow.x + sBorderSlack, b.mLow.x + sBorderSlack);
    const float end = std::min(a.mHigh.x - sBorderSlack, b.mHigh.x - sBorderSlack);
    if (begin > end) {
        return false;
    }
    const float slopeA = (a.mHigh.y - a.mLow.y) / (a.mHigh.x - a.mLow.x);
    const float baseA = a.mLow.y - slopeA * a.mLow.x;
    const float slopeB = (b.mHigh.y - b.mLow.y) / (b.mHigh.x - b.mLow.x);
    const float baseB = b.mLow.y - slopeB * b.mLow.x;
    const float stepAtBegin = (slopeB * begin + baseB) - (slopeA * begin + baseA);
    const float stepAtEnd = (slopeB * end + baseB) - (slopeA * end + baseA);
    if (stepAtBegin * stepAtEnd < 0) {
        return true;
    }
    const float most = (climb * 2) * (climb * 2);
    return stepAtBegin * stepAtBegin <= most || stepAtEnd * stepAtEnd <= most;
}

/// Whether a tile at `place` may have ground for an end of `connection`.
bool isNear(const GraphConnection& connection, const osg::Vec2i& place) {
    return connection.mStartTiles.contains(place) || connection.mEndTiles.contains(place);
}

std::uint8_t toShare(const float at, const float begin, const float end) {
    return static_cast<std::uint8_t>(std::round(std::clamp((at - begin) / (end - begin), 0.0f, 1.0f) * 255.0f));
}
} // namespace

TileGraph::TileGraph(const GraphShape& shape)
    : mTileSide(shape.mTileSide)
    , mPolygonBits(countBits(shape.mPolygonsMost))
    , mTileBits(countBits(shape.mTilesMost))
    , mSlots(static_cast<std::size_t>(shape.mTilesMost))
    , mBuckets(std::bit_ceil(std::max<std::size_t>(mSlots.size() / 4, 1)), sNone) {
    assert(mPolygonBits + mTileBits <= 22);
    for (std::uint32_t i = 0; i + 1 < mSlots.size(); ++i) {
        mSlots[i].mNext = i + 1;
    }
}

std::uint32_t TileGraph::add(GraphTile&& tile) {
    assert(!findAt(tile.getPlace()).has_value() && "a second tile at a place");
    assert(mFree != sNone && "more tiles than the graph has room for");
    assert(tile.getPolygons().size() <= std::size_t{ 1 } << mPolygonBits);
    const std::uint32_t index = mFree;
    Slot& slot = mSlots[index];
    mFree = slot.mNext;
    slot.mTile.emplace(std::move(tile));
    const osg::Vec2i place = slot.mTile->getPlace();
    slot.mNext = std::exchange(mBuckets[getBucket(place)], index);
    updateArea();

    linkInside(index);
    findRelinked(place);
    linkConnections(place);
    for (std::uint8_t side = 0; side < sSides; ++side) {
        if (const std::optional<std::uint32_t> beside = findAt(place + getStep(side))) {
            linkBorder(index, *beside, side);
            linkBorder(*beside, index, getOpposite(side));
        }
    }
    return index;
}

std::uint32_t TileGraph::remove(const osg::Vec2i& place) {
    assert(findAt(place).has_value() && "no tile there");
    std::uint32_t* at = &mBuckets[getBucket(place)];
    while (mSlots[*at].mTile->getPlace() != place) {
        at = &mSlots[*at].mNext;
    }
    const std::uint32_t index = *at;
    Slot& slot = mSlots[index];
    *at = slot.mNext;
    slot.mTile.reset();
    findRelinked(place);
    for (const std::uint32_t from : mRelinked) {
        mSlots[from].mTile->removeLinks(getRef(index, 0), getRef(index, (1u << mPolygonBits) - 1));
    }
    linkConnections(place);
    slot.mGeneration = std::max((slot.mGeneration + 1) & (0xffffffff >> (mPolygonBits + mTileBits)), 1u);
    slot.mNext = std::exchange(mFree, index);
    updateArea();
    return index;
}

std::optional<std::uint32_t> TileGraph::findAt(const osg::Vec2i& place) const {
    for (std::uint32_t i = mBuckets[getBucket(place)]; i != sNone; i = mSlots[i].mNext) {
        if (mSlots[i].mTile->getPlace() == place) {
            return i;
        }
    }
    return std::nullopt;
}

PolygonRef TileGraph::getRef(const std::uint32_t tile, const std::uint32_t polygon) const {
    return static_cast<PolygonRef>(
        mSlots[tile].mGeneration << (mPolygonBits + mTileBits) | tile << mPolygonBits | polygon
    );
}

PolygonIndices TileGraph::getIndices(const PolygonRef polygon) const {
    const auto bits = static_cast<std::underlying_type_t<PolygonRef>>(polygon);
    const PolygonIndices indices{ .mTile = bits >> mPolygonBits & ((1u << mTileBits) - 1),
        .mPolygon = bits & ((1u << mPolygonBits) - 1) };
    assert(mSlots[indices.mTile].mTile.has_value() && "a polygon of a tile that went");
    assert(getRef(indices.mTile, indices.mPolygon) == polygon && "a polygon of a tile that went");
    return indices;
}

std::size_t TileGraph::getBucket(const osg::Vec2i& place) const {
    // Two primes of no meaning.
    const std::uint32_t hash
        = 0x8da6b343 * static_cast<std::uint32_t>(place.x()) + 0xd8163841 * static_cast<std::uint32_t>(place.y());
    return hash & (mBuckets.size() - 1);
}

void TileGraph::updateArea() {
    constexpr std::int32_t most = std::numeric_limits<std::int32_t>::max();
    GraphArea area{ .mFirst{ most, most }, .mLast{ -most, -most } };
    for (const Slot& slot : mSlots) {
        if (slot.mTile.has_value()) {
            const osg::Vec2i& place = slot.mTile->getPlace();
            area.mFirst = { std::min(area.mFirst.x(), place.x()), std::min(area.mFirst.y(), place.y()) };
            area.mLast = { std::max(area.mLast.x(), place.x()), std::max(area.mLast.y(), place.y()) };
        }
    }
    mArea = area;
}

void TileGraph::findRelinked(const osg::Vec2i& place) {
    mRelinked.clear();
    for (std::uint32_t i = 0; i < mSlots.size(); ++i) {
        if (!mSlots[i].mTile.has_value()) {
            continue;
        }
        const GraphTile& tile = *mSlots[i].mTile;
        const osg::Vec2i way = tile.getPlace() - place;
        if (std::abs(way.x()) + std::abs(way.y()) <= 1
            || std::ranges::any_of(tile.getConnections(), [&](const GraphConnection& connection) {
                   return isNear(connection, place);
               })) {
            mRelinked.push_back(i);
        }
    }
}

void TileGraph::linkInside(const std::uint32_t index) {
    GraphTile& tile = *mSlots[index].mTile;
    for (std::uint32_t i = 0; i < tile.getPolygons().size(); ++i) {
        const GraphPolygon& polygon = tile.getPolygons()[i];
        if (polygon.isConnection()) {
            break;
        }
        // The last first, as each goes before those there are.
        for (std::uint8_t edge = polygon.mCorners; edge-- > 0;) {
            if ((polygon.mPast[edge] & GraphPolygon::sBorder) == 0) {
                tile.addLink(i, { .mTo = getRef(index, polygon.mPast[edge]), .mEdge = edge });
            }
        }
    }
}

std::optional<TileLanding> TileGraph::findLanding(
    const glm::vec3& end,
    const glm::vec3& other,
    const AreaType area,
    const GraphArea& tiles
) const {
    std::optional<TileLanding> best;
    for (std::int32_t x = tiles.mFirst.x(); x <= tiles.mLast.x(); ++x) {
        for (std::int32_t y = tiles.mFirst.y(); y <= tiles.mLast.y(); ++y) {
            const std::optional<std::uint32_t> index = findAt({ x, y });
            const GraphLanding* const landing
                = index.has_value() ? mSlots[*index].mTile->findLanding(end, other, area) : nullptr;
            if (landing != nullptr && (!best.has_value() || landing->isBetterThan(*best->mLanding))) {
                best = { .mTile = *index, .mLanding = landing };
            }
        }
    }
    return best.has_value() && best->mLanding->mSight != LandingSight::EndOnly ? best : std::nullopt;
}

void TileGraph::linkConnections(const osg::Vec2i& place) {
    for (const std::uint32_t index : mRelinked) {
        const std::span<const GraphConnection> connections = mSlots[index].mTile->getConnections();
        for (std::size_t i = 0; i < connections.size(); ++i) {
            if (isNear(connections[i], place)) {
                linkConnection(index, i);
            }
        }
    }
}

void TileGraph::linkConnection(const std::uint32_t index, const std::size_t connection) {
    GraphTile& tile = *mSlots[index].mTile;
    const GraphConnection& linked = tile.getConnections()[connection];
    const std::size_t ground = tile.getPolygons().size() - tile.getConnections().size();
    const auto polygon = static_cast<std::uint32_t>(ground + connection);
    const PolygonRef self = getRef(index, polygon);
    const std::array ends{ linked.mStart, linked.mEnd };
    for (std::uint32_t i = tile.getPolygons()[polygon].mFirstLink; i != sNoLink; i = tile.getLink(i).mNext) {
        if (tile.getLink(i).mEdge == 0) {
            tile.removeLinks(getIndices(tile.getLink(i).mTo).mPolygon, self, self);
        }
    }
    tile.removeLinks(polygon, PolygonRef::None, static_cast<PolygonRef>(0xffffffff));
    for (std::size_t i = 0; i < ends.size(); ++i) {
        tile.setCorner(tile.getPolygons()[polygon], i, ends[i]);
    }

    const auto start = findLanding(linked.mStart, linked.mEnd, linked.mArea, linked.mStartTiles);
    if (!start.has_value() || start->mTile != index) {
        return;
    }
    tile.setCorner(tile.getPolygons()[polygon], 0, start->mLanding->mPlace);
    tile.addLink(polygon, { .mTo = getRef(index, start->mLanding->mPolygon), .mEdge = 0 });
    tile.addLink(start->mLanding->mPolygon, { .mTo = self });
    if (const auto end = findLanding(linked.mEnd, linked.mStart, linked.mArea, linked.mEndTiles)) {
        tile.setCorner(tile.getPolygons()[polygon], 1, end->mLanding->mPlace);
        tile.addLink(polygon, { .mTo = getRef(end->mTile, end->mLanding->mPolygon), .mEdge = 1 });
    }
}

void TileGraph::linkBorder(const std::uint32_t from, const std::uint32_t to, const std::uint8_t side) {
    GraphTile& tile = *mSlots[from].mTile;
    const GraphTile& other = *mSlots[to].mTile;
    for (std::uint32_t i = 0; i < tile.getPolygons().size(); ++i) {
        const GraphPolygon& polygon = tile.getPolygons()[i];
        for (std::uint8_t edge = 0; edge < polygon.mCorners; ++edge) {
            if (!polygon.isOnBorder(edge) || polygon.getSide(edge) != side) {
                continue;
            }
            const glm::vec3& a = tile.getCorner(polygon, edge);
            const glm::vec3& b = tile.getCorner(polygon, (edge + std::size_t{ 1 }) % polygon.mCorners);
            const BorderEdge own = makeBorderEdge(a, b, side);
            for (std::uint32_t j = 0; j < other.getPolygons().size(); ++j) {
                const GraphPolygon& past = other.getPolygons()[j];
                for (std::size_t pastEdge = 0; pastEdge < past.mCorners; ++pastEdge) {
                    if (!past.isOnBorder(pastEdge) || past.getSide(pastEdge) != getOpposite(side)) {
                        continue;
                    }
                    const glm::vec3& c = other.getCorner(past, pastEdge);
                    const glm::vec3& d = other.getCorner(past, (pastEdge + 1) % past.mCorners);
                    const BorderEdge its = makeBorderEdge(c, d, side);
                    if (std::abs(getAcross(a, side) - getAcross(c, side)) > sBorderSlack
                        || !meet(own, its, other.getClimb())) {
                        continue;
                    }
                    const float along = getAlong(a, side);
                    const float end = getAlong(b, side);
                    const std::uint8_t one = toShare(std::max(own.mLow.x, its.mLow.x), along, end);
                    const std::uint8_t two = toShare(std::min(own.mHigh.x, its.mHigh.x), along, end);
                    tile.addLink(
                        i,
                        { .mTo = getRef(to, j),
                            .mEdge = edge,
                            .mSide = side,
                            .mBegin = std::min(one, two),
                            .mEnd = std::max(one, two) }
                    );
                }
            }
        }
    }
}
} // namespace Nav
