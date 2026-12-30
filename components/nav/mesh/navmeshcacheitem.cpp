#include "navmeshcacheitem.hpp"

#include <cstddef>
#include <cstdint>
#include <ostream>
#include <sstream>

#include <DetourNavMesh.h>

#include <components/nav/debugdraw/debug.hpp>
#include <components/nav/navigator/settings.hpp>
#include <components/nav/store/navmeshtilescache.hpp>
#include <components/nav/tile/exceptions.hpp>
#include <components/nav/tile/tilebytes.hpp>
#include <components/nav/tile/tileposition.hpp>

#include "navmeshtileview.hpp"

namespace {
using Nav::TilePosition;

bool removeTile(dtNavMesh& navMesh, const TilePosition& position) {
    const std::int32_t layer = 0;
    const auto tileRef = navMesh.getTileRefAt(position.x(), position.y(), layer);
    if (tileRef == 0) {
        return false;
    }
    std::uint8_t** const data = nullptr;
    std::int32_t* const dataSize = nullptr;
    return dtStatusSucceed(navMesh.removeTile(tileRef, data, dataSize));
}

dtStatus addTile(dtNavMesh& navMesh, std::uint8_t* data, std::int32_t size) {
    const std::int32_t doNotTransferOwnership = 0;
    const dtTileRef lastRef = 0;
    dtTileRef* const result = nullptr;
    return navMesh.addTile(data, size, doNotTransferOwnership, lastRef, result);
}
} // namespace

namespace Nav {
std::ostream& operator<<(std::ostream& stream, UpdateNavMeshStatus value) {
    switch (value) {
        case UpdateNavMeshStatus::ignored:
            return stream << "ignore";
        case UpdateNavMeshStatus::removed:
            return stream << "removed";
        case UpdateNavMeshStatus::added:
            return stream << "add";
        case UpdateNavMeshStatus::replaced:
            return stream << "replaced";
        case UpdateNavMeshStatus::failed:
            return stream << "failed";
        case UpdateNavMeshStatus::lost:
            return stream << "lost";
        case UpdateNavMeshStatus::cached:
            return stream << "cached";
        case UpdateNavMeshStatus::unchanged:
            return stream << "unchanged";
        case UpdateNavMeshStatus::restored:
            return stream << "restored";
    }
    return stream << "unknown(" << static_cast<std::uint32_t>(value) << ")";
}

const dtMeshTile* getTile(const dtNavMesh& navMesh, const TilePosition& position) {
    const std::int32_t layer = 0;
    return navMesh.getTileAt(position.x(), position.y(), layer);
}

NavMeshCacheItem::NavMeshCacheItem(std::size_t generation, const Settings& settings)
    : mVersion{ .mGeneration = generation, .mRevision = 0 } {
    const float side = static_cast<float>(settings.mRecast.mTileSize) * settings.mRecast.mCellSize;
    dtNavMeshParams params{};
    params.tileWidth = side;
    params.tileHeight = side;
    params.maxTiles = settings.mMaxTilesNumber;
    params.maxPolys = settings.mRecast.mMaxPolygons;
    if (!dtStatusSucceed(mImpl.init(&params))) {
        throw NavigatorException("Failed to init navmesh");
    }

    if (const dtStatus status = mQuery.init(&mImpl, settings.mDetour.mMaxNavMeshQueryNodes); !dtStatusSucceed(status)) {
        std::ostringstream error;
        error << "Failed to init navmesh query: " << WriteDtStatus{ status };
        throw std::runtime_error(error.str());
    }
}

UpdateNavMeshStatus NavMeshCacheItem::updateTile(
    const TilePosition& position,
    NavMeshTilesCache::Value&& cached,
    TileBytes&& bytes
) {
    const dtMeshTile* currentTile = getTile(mImpl, position);
    if (currentTile != nullptr && asNavMeshTileConstView(*currentTile) == asNavMeshTileConstView(bytes.mData.get())) {
        return UpdateNavMeshStatus::ignored;
    }
    bool removed = ::removeTile(mImpl, position);
    removed = mEmptyTiles.erase(position) > 0 || removed;
    const auto addStatus = addTile(mImpl, bytes.mData.get(), bytes.mSize);
    if (dtStatusSucceed(addStatus)) {
        auto tile = mUsedTiles.find(position);
        if (tile == mUsedTiles.end()) {
            mUsedTiles.emplace_hint(
                tile, position, Tile{ Version{ mVersion.mRevision, 1 }, std::move(cached), std::move(bytes) }
            );
        } else {
            ++tile->second.mVersion.mRevision;
            tile->second.mCached = std::move(cached);
            tile->second.mBytes = std::move(bytes);
        }
        ++mVersion.mRevision;
        return UpdateNavMeshStatusBuilder().added(true).removed(removed).getResult();
    }
    if (removed) {
        mUsedTiles.erase(position);
        ++mVersion.mRevision;
    }
    return UpdateNavMeshStatusBuilder().removed(removed).failed(true).getResult();
}

UpdateNavMeshStatus NavMeshCacheItem::removeTile(const TilePosition& position) {
    bool removed = ::removeTile(mImpl, position);
    removed = mEmptyTiles.erase(position) > 0 || removed;
    if (removed) {
        mUsedTiles.erase(position);
        ++mVersion.mRevision;
    }
    return UpdateNavMeshStatusBuilder().removed(removed).getResult();
}

UpdateNavMeshStatus NavMeshCacheItem::markAsEmpty(const TilePosition& position) {
    bool removed = ::removeTile(mImpl, position);
    removed = mEmptyTiles.insert(position).second || removed;
    if (removed) {
        mUsedTiles.erase(position);
        ++mVersion.mRevision;
    }
    return UpdateNavMeshStatusBuilder().removed(removed).getResult();
}

bool NavMeshCacheItem::isEmptyTile(const TilePosition& position) const {
    return mEmptyTiles.contains(position);
}
} // namespace Nav
