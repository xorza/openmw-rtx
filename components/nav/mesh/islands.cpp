#include "islands.hpp"

#include <algorithm>
#include <cassert>
#include <numeric>
#include <span>

namespace Nav {
namespace {
/// Where a polygon is: its tile's place in the mesh, and its own in the tile.
struct Place {
    std::uint32_t mTile = 0;
    std::uint32_t mPolygon = 0;
};

Place getPlace(const dtNavMesh& mesh, const dtPolyRef polygon) {
    Place place;
    std::uint32_t salt = 0;
    mesh.decodePolyId(polygon, salt, place.mTile, place.mPolygon);
    return place;
}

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

void Islands::update(const dtNavMesh& mesh, const std::uint32_t index) {
    Tile& changed = mTiles[index];
    const dtMeshTile& tile = *mesh.getTile(static_cast<std::int32_t>(index));
    if (tile.header == nullptr) {
        // Where it was is what its neighbours are found by.
        changed.mGroups.clear();
        changed.mFlags.clear();
        changed.mJoints.clear();
    } else {
        changed.mX = tile.header->x;
        changed.mY = tile.header->y;
        group(tile, index, mesh);
    }

    // A link is told in the tile it leaves, and reaches no further than the tiles round it.
    for (std::int32_t x = changed.mX - 1; x <= changed.mX + 1; ++x) {
        for (std::int32_t y = changed.mY - 1; y <= changed.mY + 1; ++y) {
            if (const dtMeshTile* const near = mesh.getTileAt(x, y, 0)) {
                join(*near, mesh.decodePolyIdTile(mesh.getPolyRefBase(near)), mesh);
            }
        }
    }
    ++mRevision;
}

bool Islands::areJoined(const dtNavMesh& mesh, const dtPolyRef from, const dtPolyRef to, const Flags include) {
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
    return numbering.mIslands[getGroup(mesh, from)] == numbering.mIslands[getGroup(mesh, to)];
}

void Islands::group(const dtMeshTile& from, const std::uint32_t index, const dtNavMesh& mesh) {
    const std::span<const dtPoly> polygons(from.polys, static_cast<std::size_t>(from.header->polyCount));
    reset(mScratch, polygons.size());
    for (std::uint32_t i = 0; i < polygons.size(); ++i) {
        for (std::uint32_t link = polygons[i].firstLink; link != DT_NULL_LINK; link = from.links[link].next) {
            const Place other = getPlace(mesh, from.links[link].ref);
            if (other.mTile == index && polygons[other.mPolygon].flags == polygons[i].flags) {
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
            tile.mFlags.push_back(polygons[i].flags);
        } else {
            tile.mGroups[i] = tile.mGroups[mScratch[i]];
        }
    }
}

void Islands::join(const dtMeshTile& from, const std::uint32_t index, const dtNavMesh& mesh) {
    Tile& tile = mTiles[index];
    tile.mJoints.clear();
    for (std::uint32_t i = 0; i < tile.mGroups.size(); ++i) {
        for (std::uint32_t link = from.polys[i].firstLink; link != DT_NULL_LINK; link = from.links[link].next) {
            const Place other = getPlace(mesh, from.links[link].ref);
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

std::uint32_t Islands::getGroup(const dtNavMesh& mesh, const dtPolyRef polygon) const {
    const Place place = getPlace(mesh, polygon);
    assert(place.mTile < mTiles.size());
    assert(place.mPolygon < mTiles[place.mTile].mGroups.size());
    return mStarts[place.mTile] + mTiles[place.mTile].mGroups[place.mPolygon];
}
} // namespace Nav
