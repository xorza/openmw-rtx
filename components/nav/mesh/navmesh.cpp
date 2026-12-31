#include "navmesh.hpp"

#include <algorithm>
#include <cassert>
#include <utility>

#include <components/nav/tile/buildsettings.hpp>
#include <components/nav/tile/settingsutils.hpp>

#include "detoursettings.hpp"

namespace Nav {
NavMesh::NavMesh(const BuildSettings& settings, const DetourSettings& detour, const std::int32_t tilesMost)
    : mTilesMost(static_cast<std::size_t>(tilesMost))
    , mArea{ .mReach = TileReach::holdingAtMost(tilesMost) }
    , mSlots(mArea.mReach)
    , mGraph({ .mTileSide = getTileSize(settings), .mTilesMost = tilesMost, .mPolygonsMost = settings.mMaxPolygons })
    , mIslands(mTilesMost)
    , mQueries(mGraph, mIslands, detour, settings) {}

void NavMesh::setArea(const TileArea& area) {
    assert(area.mReach == mArea.mReach);
    const std::scoped_lock lock(mMutex);
    mArea = area;
    for (Slot& slot : mSlots.getSlots()) {
        if (slot.mState == TileState::Unknown || mArea.contains(slot.mTile)) {
            continue;
        }
        if (slot.mState == TileState::Walkable) {
            mLeft.push_back(slot.mTile);
            --mWalkable;
            ++mRevision;
        }
        slot = Slot{};
    }
}

bool NavMesh::removeLeft() {
    const std::scoped_lock lock(mMutex);
    if (mLeft.empty()) {
        return false;
    }
    removeLastLeft();
    return true;
}

TileState NavMesh::getState(const TilePosition& tile) const {
    const std::scoped_lock lock(mMutex);
    const Slot& slot = mSlots.at(tile);
    return slot.mTile == tile ? slot.mState : TileState::Unknown;
}

void NavMesh::put(GraphTile&& tile) {
    const std::scoped_lock lock(mMutex);
    if (!mArea.contains(tile.getPlace())) {
        return;
    }
    Slot& slot = makeRoom(tile.getPlace());
    // The graph has one tile a place, and as many in all as it was made for.
    if (const auto left = std::ranges::find(mLeft, tile.getPlace()); left != mLeft.end()) {
        std::swap(*left, mLeft.back());
        removeLastLeft();
    }
    while (mWalkable + mLeft.size() >= mTilesMost) {
        assert(!mLeft.empty() && "an area of more tiles than the mesh has room for");
        removeLastLeft();
    }

    mIslands.update(mGraph, mGraph.add(std::move(tile)));
    slot.mState = TileState::Walkable;
    slot.mRevision = ++mRevision;
    ++slot.mPuts;
    ++mWalkable;
}

void NavMesh::putEmpty(const TilePosition& tile) {
    const std::scoped_lock lock(mMutex);
    if (mArea.contains(tile)) {
        makeRoom(tile).mState = TileState::Empty;
    }
}

std::uint64_t NavMesh::getRevision() const {
    const std::scoped_lock lock(mMutex);
    return mRevision;
}

void NavMesh::collectTiles(std::vector<TilePuts>& tiles) const {
    tiles.clear();
    const std::scoped_lock lock(mMutex);
    for (const Slot& slot : mSlots.getSlots()) {
        if (slot.mState == TileState::Walkable) {
            tiles.push_back({ .mTile = slot.mTile, .mRevision = slot.mRevision, .mPuts = slot.mPuts });
        }
    }
}

NavMesh::Slot& NavMesh::makeRoom(const TilePosition& tile) {
    Slot& slot = mSlots.at(tile);
    if (slot.mState == TileState::Unknown) {
        slot.mTile = tile;
        return slot;
    }
    assert(slot.mTile == tile && "a tile of the area shares its slot with another");
    if (slot.mState == TileState::Walkable) {
        removeTile(tile);
        --mWalkable;
        ++mRevision;
    }
    slot.mState = TileState::Unknown;
    return slot;
}

void NavMesh::removeTile(const TilePosition& tile) {
    mIslands.update(mGraph, mGraph.remove(tile));
}

void NavMesh::removeLastLeft() {
    removeTile(mLeft.back());
    mLeft.pop_back();
}
} // namespace Nav
