#include "placeindex.hpp"

#include <algorithm>
#include <bit>
#include <cassert>
#include <functional>
#include <limits>

#include <components/common/bytes/valuebytes.hpp>

namespace Nav {
namespace {
struct IndexedTile {
    ContentStore::Key mKey;
    std::uint32_t mPlace;

    auto operator<=>(const IndexedTile&) const = default;
};
} // namespace

PlaceIndex::PlaceIndex(const std::span<const StoredPlace> places) {
    std::size_t count = 0;
    for (const StoredPlace& place : places) {
        count += place.mTiles.size();
    }

    std::vector<IndexedTile> ordered;
    ordered.reserve(count);
    mPlaces.reserve(places.size());
    for (const StoredPlace& place : places) {
        assert(mPlaces.size() <= std::numeric_limits<std::uint32_t>::max());
        const auto number = static_cast<std::uint32_t>(mPlaces.size());
        mPlaces.push_back(place.mKey);
        for (const ContentStore::Key& tile : place.mTiles) {
            ordered.push_back({ .mKey = tile, .mPlace = number });
        }
    }
    // The place number breaks ties so each shared tile goes to its first place.
    std::ranges::sort(ordered);
    const auto duplicates = std::ranges::unique(ordered, {}, &IndexedTile::mKey);
    ordered.erase(duplicates.begin(), duplicates.end());
    mTiles.reserve(ordered.size());
    mPlaceOfTile.reserve(ordered.size());
    for (const IndexedTile& tile : ordered) {
        mTiles.push_back(tile.mKey);
        mPlaceOfTile.push_back(tile.mPlace);
    }
    indexPrefixes();
}

std::optional<PlaceIndex> PlaceIndex::parse(std::span<const std::byte> bytes) {
    std::uint64_t placeCount = 0;
    std::uint64_t tileCount = 0;
    PlaceIndex index;
    const bool reads = Common::takeValue(bytes, placeCount) && Common::takeValue(bytes, tileCount)
        && Common::takeValues(bytes, placeCount, index.mPlaces) && Common::takeValues(bytes, tileCount, index.mTiles)
        && Common::takeValues(bytes, tileCount, index.mPlaceOfTile) && bytes.empty()
        && std::ranges::adjacent_find(index.mTiles, std::greater_equal{}) == index.mTiles.end()
        && std::ranges::all_of(index.mPlaceOfTile, [placeCount](const std::uint32_t place) {
               return place < placeCount;
           });
    if (!reads) {
        return std::nullopt;
    }
    index.indexPrefixes();
    return index;
}

ByteBuffer PlaceIndex::getBytes() const {
    const std::span places(mPlaces);
    const std::span tiles(mTiles);
    const std::span numbers(mPlaceOfTile);
    ByteBuffer bytes;
    bytes.reserve(2 * sizeof(std::uint64_t) + places.size_bytes() + tiles.size_bytes() + numbers.size_bytes());
    Common::putValue(bytes, std::uint64_t{ places.size() });
    Common::putValue(bytes, std::uint64_t{ tiles.size() });
    Common::putValues(bytes, places);
    Common::putValues(bytes, tiles);
    Common::putValues(bytes, numbers);
    return bytes;
}

std::size_t PlaceIndex::prefixOf(const ContentStore::Key& tile) const {
    return tile.mHash.front() >> mPrefixShift;
}

void PlaceIndex::indexPrefixes() {
    // Four to eight keys per prefix on average. Searches remain logarithmic even if all keys share a prefix.
    const auto bits = std::bit_width(mTiles.size() / 8);
    if (bits == 0) {
        return;
    }
    mPrefixShift = std::numeric_limits<std::uint64_t>::digits - bits;
    const std::size_t count = std::size_t{ 1 } << bits;
    mStarts.reserve(count + 1);
    for (std::size_t i = 0; i < mTiles.size(); ++i) {
        const std::size_t prefix = prefixOf(mTiles[i]);
        if (prefix >= mStarts.size()) {
            mStarts.resize(prefix + 1, i);
        }
    }
    mStarts.resize(count + 1, mTiles.size());
}

std::optional<ContentStore::Key> PlaceIndex::findPlace(const ContentStore::Key& tile) const {
    std::span keys(mTiles);
    std::size_t begin = 0;
    if (!mStarts.empty()) {
        const std::size_t prefix = prefixOf(tile);
        begin = mStarts[prefix];
        keys = keys.subspan(begin, mStarts[prefix + 1] - begin);
    }
    const auto found = std::ranges::lower_bound(keys, tile);
    if (found == keys.end() || *found != tile) {
        return std::nullopt;
    }
    const std::size_t index = begin + static_cast<std::size_t>(found - keys.begin());
    return mPlaces[mPlaceOfTile[index]];
}
} // namespace Nav
