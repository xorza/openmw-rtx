#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

#include <components/common/bytes/bytebuffer.hpp>
#include <components/contentstore/key.hpp>

namespace Nav {
/// A place of the game that was built ahead of play, by its key (`makePlaceKey`) and its tiles' keys.
struct StoredPlace {
    ContentStore::Key mKey;

    /// In order, each once.
    std::vector<ContentStore::Key> mTiles;
};

/// Which place of a content holds a tile. Made whole and never changed, so any thread may ask it.
class PlaceIndex {
public:
    PlaceIndex() = default;

    explicit PlaceIndex(std::span<const StoredPlace> places);

    /// What `getBytes` gave, or nothing for bytes that are no index.
    static std::optional<PlaceIndex> parse(std::span<const std::byte> bytes);

    ByteBuffer getBytes() const;

    /// The place that has `tile`, the first of them, or nothing for one that none has.
    std::optional<ContentStore::Key> findPlace(const ContentStore::Key& tile) const;

private:
    std::vector<ContentStore::Key> mPlaces;
    std::vector<ContentStore::Key> mTiles;
    std::vector<std::uint32_t> mPlaceOfTile;

    std::vector<std::size_t> mStarts;
    std::int32_t mPrefixShift = 0;

    std::size_t prefixOf(const ContentStore::Key& tile) const;
    void indexPrefixes();
};
} // namespace Nav
