#include "navmesh.hpp"

#include <algorithm>
#include <cassert>
#include <stdexcept>
#include <utility>

#include <components/nav/tile/buildsettings.hpp>
#include <components/nav/tile/settingsutils.hpp>

#include "detoursettings.hpp"

namespace Nav {
NavMesh::NavMesh(const BuildSettings& settings, const DetourSettings& detour, const std::int32_t tilesMost)
    : mTilesMost(static_cast<std::size_t>(tilesMost))
    , mArea{ .mReach = TileReach::holdingAtMost(tilesMost) }
    , mSlots(mArea.mReach)
    , mQueries(mMesh, detour, mTilesMost) {
    dtNavMeshParams params{};
    params.tileWidth = getTileSize(settings);
    params.tileHeight = getTileSize(settings);
    params.maxTiles = tilesMost;
    params.maxPolys = settings.mMaxPolygons;
    if (dtStatusFailed(mMesh.init(&params))) {
        throw std::runtime_error("Failed to make a navigation mesh");
    }
}

void NavMesh::setArea(const TileArea& area) {
    assert(area.mReach == mArea.mReach);
    const std::scoped_lock lock(mMutex);
    mArea = area;
    for (Slot& slot : mSlots.getSlots()) {
        if (slot.mState == TileState::Unknown || mArea.contains(slot.mTile)) {
            continue;
        }
        if (slot.mState == TileState::Walkable) {
            mLeft.push_back({ .mTile = slot.mTile, .mRef = slot.mRef, .mBytes = std::move(slot.mBytes) });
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

void NavMesh::put(const TilePosition& tile, TileBytes&& bytes) {
    const std::scoped_lock lock(mMutex);
    if (!mArea.contains(tile)) {
        return;
    }
    Slot& slot = makeRoom(tile);
    // Detour has one tile a place, and as many in all as it was made for.
    if (const auto left = std::ranges::find(mLeft, tile, &Left::mTile); left != mLeft.end()) {
        std::swap(*left, mLeft.back());
        removeLastLeft();
    }
    while (mWalkable + mLeft.size() >= mTilesMost) {
        assert(!mLeft.empty() && "an area of more tiles than the mesh has room for");
        removeLastLeft();
    }

    constexpr std::int32_t flags = 0;
    [[maybe_unused]] const dtStatus status
        = mMesh.addTile(bytes.mData.get(), bytes.mSize, flags, dtTileRef{ 0 }, &slot.mRef);
    assert(dtStatusSucceed(status));
    updateIslands(slot.mRef);
    slot.mState = TileState::Walkable;
    slot.mBytes = std::move(bytes);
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
        removeTile(slot.mRef);
        slot.mBytes = {};
        --mWalkable;
        ++mRevision;
    }
    slot.mState = TileState::Unknown;
    return slot;
}

void NavMesh::removeTile(const dtTileRef ref) {
    // Its bytes are this mesh's, so none are handed back.
    [[maybe_unused]] const dtStatus status = mMesh.removeTile(ref, nullptr, nullptr);
    assert(dtStatusSucceed(status));
    updateIslands(ref);
}

void NavMesh::updateIslands(const dtTileRef ref) {
    mQueries.mIslands.update(mMesh, mMesh.decodePolyIdTile(ref));
}

void NavMesh::removeLastLeft() {
    removeTile(mLeft.back().mRef);
    mLeft.pop_back();
}
} // namespace Nav
