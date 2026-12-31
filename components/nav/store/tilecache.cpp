#include "tilecache.hpp"

#include <cassert>
#include <optional>
#include <utility>
#include <vector>

#include "tilestore.hpp"

namespace Nav {
namespace {
using Pack = std::shared_ptr<const TilePack>;

/// The tile in `pack`, whose owner the answer then is, or null.
std::shared_ptr<const TileMesh> findIn(const Pack& pack, const ContentStore::Key& tile) {
    const TileMesh* const mesh = pack->find(tile);
    return mesh != nullptr ? std::shared_ptr<const TileMesh>(pack, mesh) : nullptr;
}

Resource::Loaded<Pack> makeLoaded(TilePack tiles) {
    Pack pack = std::make_shared<const TilePack>(std::move(tiles));
    const std::uint64_t bytes = pack->getHeldBytes();
    return { .mValue = std::move(pack), .mBytes = bytes };
}
} // namespace

TileCache::TileCache(TileStore* const store, Resource::CacheBudget& budget, PlaceIndex places)
    : mStore(store)
    , mPlaces(std::move(places))
    , mPacks(budget, Resource::EvictionTurn::First) {}

std::shared_ptr<const TileMesh> TileCache::find(const ContentStore::Key& tile) {
    mAsked.fetch_add(1, std::memory_order_relaxed);
    std::shared_ptr<const TileMesh> mesh = findStored(tile);
    if (mesh != nullptr) {
        mFound.fetch_add(1, std::memory_order_relaxed);
    }
    return mesh;
}

std::shared_ptr<const TileMesh> TileCache::findStored(const ContentStore::Key& tile) {
    const std::optional<ContentStore::Key> place = mStore != nullptr ? mPlaces.findPlace(tile) : std::nullopt;
    if (place.has_value()) {
        const Pack pack = mPacks.getOrLoad(*place, [&] { return makeLoaded(mStore->readPlace(*place)); });
        if (std::shared_ptr<const TileMesh> mesh = findIn(pack, tile)) {
            return mesh;
        }
    }

    // One of play's own, or one of a place whose file went or never came to hold it.
    if (const Pack pack = mPacks.getRefFromObjectCache(tile)) {
        return findIn(pack, tile);
    }
    std::optional<TileMesh> read = mStore != nullptr ? mStore->readTile(tile) : std::nullopt;
    return read.has_value() ? findIn(keepAlone(tile, std::move(*read)), tile) : nullptr;
}

void TileCache::keep(const ContentStore::Key& tile, TileMesh mesh) {
    mBuilt.fetch_add(1, std::memory_order_relaxed);
    const Pack pack = keepAlone(tile, std::move(mesh));
    if (mStore != nullptr) {
        const TileMesh* const kept = pack->find(tile);
        assert(kept != nullptr);
        mStore->write(tile, *kept);
    }
}

TileCache::Pack TileCache::keepAlone(const ContentStore::Key& tile, TileMesh mesh) {
    return mPacks.getOrLoad(tile, [&] {
        std::vector<StoredTile> tiles;
        tiles.push_back({ .mKey = tile, .mMesh = std::move(mesh) });
        return makeLoaded(TilePack(std::move(tiles)));
    });
}

TileCacheStats TileCache::getStats() const {
    return TileCacheStats{
        .mPacks = mPacks.getStats(),
        .mAsked = mAsked.load(std::memory_order_relaxed),
        .mFound = mFound.load(std::memory_order_relaxed),
        .mBuilt = mBuilt.load(std::memory_order_relaxed),
    };
}
} // namespace Nav
