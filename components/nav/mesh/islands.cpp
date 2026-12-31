#include "islands.hpp"

#include <algorithm>
#include <cassert>
#include <numeric>
#include <optional>
#include <span>

#include <components/nav/graph/graphtile.hpp>
#include <components/nav/graph/tilegraph.hpp>

namespace Nav {
namespace {
/// The least member of the set `member` is in, each member naming one no greater than itself.
std::uint32_t findRoot(const std::span<std::uint32_t> sets, std::uint32_t member) {
    while (sets[member] != member) {
        sets[member] = sets[sets[member]];
        member = sets[member];
    }
    return member;
}

void unite(const std::span<std::uint32_t> sets, const std::uint32_t one, const std::uint32_t other) {
    const std::uint32_t a = findRoot(sets, one);
    const std::uint32_t b = findRoot(sets, other);
    sets[std::max(a, b)] = std::min(a, b);
}

/// Has each member name its set's least.
void flatten(const std::span<std::uint32_t> sets) {
    for (std::uint32_t& set : sets) {
        set = sets[set];
    }
}

void reset(std::vector<std::uint32_t>& sets, const std::size_t size) {
    sets.resize(size);
    std::iota(sets.begin(), sets.end(), 0u);
}
} // namespace

Islands::Islands(const std::size_t tilesMost)
    : mTiles(tilesMost) {}

void Islands::update(const TileGraph& graph, const std::uint32_t index) {
    Tile& changed = mTiles[index];
    const GraphTile* const tile = graph.getTile(index);
    if (tile == nullptr) {
        // Where it was is what its neighbours are found by.
        changed.mGroups.clear();
        changed.mFlags.clear();
        changed.mJoints.clear();
    } else {
        changed.mPlace = tile->getPlace();
        group(*tile, index, graph);
    }

    // A link is told in the tile it leaves, and reaches no further than the tiles round it.
    for (std::int32_t x = -1; x <= 1; ++x) {
        for (std::int32_t y = -1; y <= 1; ++y) {
            if (const std::optional<std::uint32_t> beside = graph.findAt(changed.mPlace + osg::Vec2i(x, y))) {
                join(*graph.getTile(*beside), *beside, graph);
            }
        }
    }
    ++mRevision;
}

bool Islands::areJoined(const TileGraph& graph, const PolygonRef from, const PolygonRef to, const Flags include) {
    const Flags known = include & (sFlagSets - 1);
    if (mStartsRevision != mRevision) {
        mStarts.clear();
        std::uint32_t count = 0;
        for (const Tile& tile : mTiles) {
            mStarts.push_back(count);
            count += static_cast<std::uint32_t>(tile.mFlags.size());
        }
        mStarts.push_back(count);
        mStartsRevision = mRevision;
    }
    Numbering& numbering = mNumberings[known];
    if (numbering.mRevision != mRevision) {
        number(numbering, known);
        numbering.mRevision = mRevision;
    }
    return numbering.mIslands[getGroup(graph, from)] == numbering.mIslands[getGroup(graph, to)];
}

void Islands::group(const GraphTile& from, const std::uint32_t index, const TileGraph& graph) {
    const std::span<const GraphPolygon> polygons = from.getPolygons();
    reset(mScratch, polygons.size());
    for (std::uint32_t i = 0; i < polygons.size(); ++i) {
        for (std::uint32_t link = polygons[i].mFirstLink; link != sNoLink; link = from.getLink(link).mNext) {
            const PolygonIndices other = graph.getIndices(from.getLink(link).mTo);
            if (other.mTile == index && polygons[other.mPolygon].mFlags == polygons[i].mFlags) {
                unite(mScratch, i, other.mPolygon);
            }
        }
    }
    flatten(mScratch);

    Tile& tile = mTiles[index];
    tile.mGroups.resize(polygons.size());
    tile.mFlags.clear();
    for (std::uint32_t i = 0; i < polygons.size(); ++i) {
        if (mScratch[i] == i) {
            tile.mGroups[i] = static_cast<std::uint16_t>(tile.mFlags.size());
            tile.mFlags.push_back(polygons[i].mFlags);
        } else {
            tile.mGroups[i] = tile.mGroups[mScratch[i]];
        }
    }
}

void Islands::join(const GraphTile& from, const std::uint32_t index, const TileGraph& graph) {
    Tile& tile = mTiles[index];
    tile.mJoints.clear();
    for (std::uint32_t i = 0; i < tile.mGroups.size(); ++i) {
        for (std::uint32_t link = from.getPolygons()[i].mFirstLink; link != sNoLink; link = from.getLink(link).mNext) {
            const PolygonIndices other = graph.getIndices(from.getLink(link).mTo);
            const Joint joint{
                .mTile = other.mTile, .mOwn = tile.mGroups[i], .mOther = mTiles[other.mTile].mGroups[other.mPolygon]
            };
            const bool isInside = joint.mTile == index && joint.mOwn == joint.mOther;
            if (!isInside && (tile.mJoints.empty() || tile.mJoints.back() != joint)) {
                tile.mJoints.push_back(joint);
            }
        }
    }
    std::ranges::sort(tile.mJoints);
    const auto repeated = std::ranges::unique(tile.mJoints);
    tile.mJoints.erase(repeated.begin(), repeated.end());
}

void Islands::number(Numbering& numbering, const Flags include) {
    reset(numbering.mIslands, mStarts.back());
    for (std::size_t i = 0; i < mTiles.size(); ++i) {
        const Tile& tile = mTiles[i];
        for (const Joint& joint : tile.mJoints) {
            const bool isOpen
                = (tile.mFlags[joint.mOwn] & include) != 0 && (mTiles[joint.mTile].mFlags[joint.mOther] & include) != 0;
            if (isOpen) {
                unite(numbering.mIslands, mStarts[i] + joint.mOwn, mStarts[joint.mTile] + joint.mOther);
            }
        }
    }
    flatten(numbering.mIslands);
}

std::uint32_t Islands::getGroup(const TileGraph& graph, const PolygonRef polygon) const {
    const PolygonIndices place = graph.getIndices(polygon);
    assert(place.mTile < mTiles.size());
    assert(place.mPolygon < mTiles[place.mTile].mGroups.size());
    return mStarts[place.mTile] + mTiles[place.mTile].mGroups[place.mPolygon];
}
} // namespace Nav
