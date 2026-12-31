#include "tilepack.hpp"

#include <algorithm>
#include <cassert>
#include <functional>
#include <utility>

namespace Nav {
TilePack::TilePack(std::vector<StoredTile> tiles)
    : mTiles(std::move(tiles)) {
    std::ranges::sort(mTiles, {}, &StoredTile::mKey);
    assert(std::ranges::adjacent_find(mTiles, std::equal_to{}, &StoredTile::mKey) == mTiles.end());
}

const TileMesh* TilePack::find(const ContentStore::Key& tile) const {
    const auto found = std::ranges::lower_bound(mTiles, tile, {}, &StoredTile::mKey);
    return found != mTiles.end() && found->mKey == tile ? &found->mMesh : nullptr;
}

std::uint64_t TilePack::getHeldBytes() const {
    std::uint64_t bytes = sizeof(TilePack) + mTiles.capacity() * sizeof(StoredTile);
    for (const StoredTile& tile : mTiles) {
        bytes += tile.mMesh.getBytes().size();
    }
    return bytes;
}
} // namespace Nav
