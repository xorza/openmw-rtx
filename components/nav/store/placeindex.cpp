#include "placeindex.hpp"

#include <algorithm>
#include <functional>
#include <utility>

#include <components/misc/valuebytes.hpp>

namespace Nav {
PlaceIndex::PlaceIndex(const std::span<const StoredPlace> places) {
    for (const StoredPlace& place : places) {
        const auto number = static_cast<std::uint32_t>(mPlaces.size());
        mPlaces.push_back(place.mKey);
        for (const ContentStore::Key& tile : place.mTiles) {
            mTiles.push_back({ .mKey = tile, .mPlace = number });
        }
    }
    // Of the places that hold one tile, the first.
    std::ranges::sort(mTiles, {}, [](const IndexedTile& tile) { return std::pair(tile.mKey, tile.mPlace); });
    mTiles.erase(std::ranges::unique(mTiles, {}, &IndexedTile::mKey).begin(), mTiles.end());
    mTiles.shrink_to_fit();
}

std::optional<PlaceIndex> PlaceIndex::parse(std::span<const std::byte> bytes) {
    std::uint64_t placeCount = 0;
    std::uint64_t tileCount = 0;
    std::vector<ContentStore::Key> places;
    std::vector<ContentStore::Key> tiles;
    std::vector<std::uint32_t> placeOfTile;
    const bool reads = Misc::takeValue(bytes, placeCount) && Misc::takeValue(bytes, tileCount)
        && Misc::takeValues(bytes, placeCount, places) && Misc::takeValues(bytes, tileCount, tiles)
        && Misc::takeValues(bytes, tileCount, placeOfTile) && bytes.empty()
        && std::ranges::adjacent_find(tiles, std::greater_equal{}) == tiles.end()
        && std::ranges::all_of(placeOfTile, [&](const std::uint32_t place) { return place < placeCount; });
    if (!reads) {
        return std::nullopt;
    }

    PlaceIndex index;
    index.mPlaces = std::move(places);
    index.mTiles.reserve(tiles.size());
    for (std::size_t i = 0; i < tiles.size(); ++i) {
        index.mTiles.push_back({ .mKey = tiles[i], .mPlace = placeOfTile[i] });
    }
    return index;
}

Misc::ByteBuffer PlaceIndex::getBytes() const {
    std::vector<ContentStore::Key> tiles;
    std::vector<std::uint32_t> placeOfTile;
    tiles.reserve(mTiles.size());
    placeOfTile.reserve(mTiles.size());
    for (const IndexedTile& tile : mTiles) {
        tiles.push_back(tile.mKey);
        placeOfTile.push_back(tile.mPlace);
    }
    Misc::ByteBuffer bytes;
    Misc::putValue(bytes, std::uint64_t{ mPlaces.size() });
    Misc::putValue(bytes, std::uint64_t{ tiles.size() });
    Misc::putValues(bytes, std::span<const ContentStore::Key>(mPlaces));
    Misc::putValues(bytes, std::span<const ContentStore::Key>(tiles));
    Misc::putValues(bytes, std::span<const std::uint32_t>(placeOfTile));
    return bytes;
}

std::optional<ContentStore::Key> PlaceIndex::findPlace(const ContentStore::Key& tile) const {
    const auto indexed = std::ranges::lower_bound(mTiles, tile, {}, &IndexedTile::mKey);
    return indexed != mTiles.end() && indexed->mKey == tile ? std::optional(mPlaces[indexed->mPlace]) : std::nullopt;
}
} // namespace Nav
