#include "tilestore.hpp"

#include <algorithm>
#include <array>
#include <cassert>
#include <cstring>
#include <exception>
#include <optional>
#include <type_traits>
#include <utility>

#include <components/debug/debuglog.hpp>
#include <components/misc/bytebuffer.hpp>
#include <components/misc/compression.hpp>

namespace Nav {
namespace {
/// What the store's entries are: one tile, all the tiles of a place, and where the tiles of a content's places are.
constexpr std::uint32_t sTileKind = 0;
constexpr std::uint32_t sPlaceKind = 1;
constexpr std::uint32_t sIndexKind = 2;

constexpr std::array<std::uint32_t, 3> sVersions{ TileStore::sVersion, TileStore::sVersion, TileStore::sVersion };
constexpr ContentStore::Policy sPolicy{ .mVersions = sVersions };

/// The most an LZ4 block expands by: a literal run of one byte and a match of 255 at a time.
constexpr std::size_t sLz4ExpansionMost = 255;

/// A tile in a place's payload: a count of these, then as many, then the tiles' blocks in that order.
struct PlacedTile {
    ContentStore::Key mKey;
    std::uint64_t mSize = 0;
};

static_assert(std::has_unique_object_representations_v<PlacedTile>);

template <class T>
void append(std::vector<std::byte>& into, const std::span<const T> values) {
    static_assert(std::has_unique_object_representations_v<T>);
    const std::span<const std::byte> bytes = std::as_bytes(values);
    into.insert(into.end(), bytes.begin(), bytes.end());
}

template <class T>
void append(std::vector<std::byte>& into, const T& value) {
    append(into, std::span<const T>(&value, 1));
}

/// Values taken off the front of a payload, which holds no fewer than it was asked for or answers so.
class Reader {
public:
    explicit Reader(const std::span<const std::byte> bytes)
        : mBytes(bytes) {}

    /// Makes `into` the next `count` values.
    template <class T>
    bool take(const std::uint64_t count, std::vector<T>& into) {
        if (count > mBytes.size() / sizeof(T)) {
            return false;
        }
        into.resize(count);
        if (count != 0) {
            std::memcpy(into.data(), mBytes.data(), count * sizeof(T));
        }
        mBytes = mBytes.subspan(count * sizeof(T));
        return true;
    }

    bool takeCount(std::uint64_t& into) {
        if (mBytes.size() < sizeof(into)) {
            return false;
        }
        std::memcpy(&into, mBytes.data(), sizeof(into));
        mBytes = mBytes.subspan(sizeof(into));
        return true;
    }

    std::optional<std::span<const std::byte>> takeBytes(const std::uint64_t count) {
        if (count > mBytes.size()) {
            return std::nullopt;
        }
        const std::span<const std::byte> taken = mBytes.first(count);
        mBytes = mBytes.subspan(count);
        return taken;
    }

    bool isEnd() const { return mBytes.empty(); }

private:
    std::span<const std::byte> mBytes;
};

Misc::ByteBuffer pack(const std::vector<std::byte>& bytes) {
    const std::vector<std::byte> packed = Misc::compress(bytes);
    return Misc::ByteBuffer(packed.begin(), packed.end());
}

/// What `payload` was packed from, or nothing where it does not read. The payload is what this store wrote, its digest
/// checked, so one that does not read is one a fault in this code wrote. **The size it states is bounded before it is
/// allocated for**: `Misc::compress` writes it ahead of the LZ4 block, and LZ4 expands a block at most 255 times, so a
/// payload that states more is none of ours, where an allocation of what a fault wrote there failed or ended the
/// process.
std::optional<std::vector<std::byte>> unpack(const Misc::ByteBuffer& payload) {
    std::size_t stated = 0;
    if (payload.size() <= sizeof(stated)) {
        return std::nullopt;
    }
    std::memcpy(&stated, payload.data(), sizeof(stated));
    if (stated > (payload.size() - sizeof(stated)) * sLz4ExpansionMost) {
        return std::nullopt;
    }
    try {
        return Misc::decompress(std::vector<std::byte>(payload.begin(), payload.end()));
    } catch (const std::exception& e) {
        Log(Debug::Warning) << "Stored navmesh tiles could not be read, and are made again: " << e.what();
        return std::nullopt;
    }
}

std::optional<std::vector<StoredTile>> parsePlace(const std::span<const std::byte> bytes) {
    Reader reader(bytes);
    std::uint64_t count = 0;
    std::vector<PlacedTile> placed;
    if (!reader.takeCount(count) || !reader.take(count, placed)) {
        return std::nullopt;
    }
    std::vector<StoredTile> tiles;
    tiles.reserve(placed.size());
    for (const PlacedTile& tile : placed) {
        const std::optional<std::span<const std::byte>> block = reader.takeBytes(tile.mSize);
        if (!block.has_value()) {
            return std::nullopt;
        }
        std::optional<TileMesh> mesh = TileMesh::parse(Misc::ByteBuffer(block->begin(), block->end()));
        if (!mesh.has_value()) {
            return std::nullopt;
        }
        tiles.push_back({ .mKey = tile.mKey, .mMesh = std::move(*mesh) });
    }
    return reader.isEnd() ? std::optional(std::move(tiles)) : std::nullopt;
}
} // namespace

TileStore::TileStore(const std::filesystem::path& directory)
    : mStore(directory, sPolicy) {}

bool TileStore::readIndex(const ContentStore::Key& content) {
    mPlaces.clear();
    mIndex.clear();
    Misc::ByteBuffer payload;
    if (!mStore.read(content, sIndexKind, sVersion, payload)) {
        return false;
    }

    Reader reader(payload);
    std::uint64_t placeCount = 0;
    std::uint64_t tileCount = 0;
    std::vector<ContentStore::Key> places;
    std::vector<ContentStore::Key> tiles;
    std::vector<std::uint32_t> placeOfTile;
    const bool reads = reader.takeCount(placeCount) && reader.takeCount(tileCount) && reader.take(placeCount, places)
        && reader.take(tileCount, tiles) && reader.take(tileCount, placeOfTile) && reader.isEnd()
        && std::ranges::adjacent_find(tiles, std::greater_equal{}) == tiles.end()
        && std::ranges::all_of(placeOfTile, [&](const std::uint32_t place) { return place < placeCount; });
    if (!reads) {
        mStore.discard(content, sIndexKind);
        return false;
    }

    mPlaces = std::move(places);
    mIndex.reserve(tiles.size());
    for (std::size_t i = 0; i < tiles.size(); ++i) {
        mIndex.push_back({ .mKey = tiles[i], .mPlace = placeOfTile[i] });
    }
    return true;
}

void TileStore::writeIndex(const ContentStore::Key& content, const std::span<const StoredPlace> places) {
    mPlaces.clear();
    mIndex.clear();
    for (const StoredPlace& place : places) {
        const auto number = static_cast<std::uint32_t>(mPlaces.size());
        mPlaces.push_back(place.mKey);
        for (const ContentStore::Key& tile : place.mTiles) {
            mIndex.push_back({ .mKey = tile, .mPlace = number });
        }
    }
    // Of the places that hold one tile, the first.
    std::ranges::sort(mIndex, {}, [](const IndexedTile& tile) { return std::pair(tile.mKey, tile.mPlace); });
    mIndex.erase(std::ranges::unique(mIndex, {}, &IndexedTile::mKey).begin(), mIndex.end());
    mIndex.shrink_to_fit();

    std::vector<ContentStore::Key> tiles;
    std::vector<std::uint32_t> placeOfTile;
    tiles.reserve(mIndex.size());
    placeOfTile.reserve(mIndex.size());
    for (const IndexedTile& tile : mIndex) {
        tiles.push_back(tile.mKey);
        placeOfTile.push_back(tile.mPlace);
    }
    std::vector<std::byte> bytes;
    append(bytes, std::uint64_t{ mPlaces.size() });
    append(bytes, std::uint64_t{ tiles.size() });
    append(bytes, std::span<const ContentStore::Key>(mPlaces));
    append(bytes, std::span<const ContentStore::Key>(tiles));
    append(bytes, std::span<const std::uint32_t>(placeOfTile));
    // Keys, which do not pack.
    write(content, sIndexKind, Misc::ByteBuffer(bytes.begin(), bytes.end()));
}

bool TileStore::holdsPlace(const ContentStore::Key& place) {
    return mStore.holds(place, sPlaceKind);
}

void TileStore::writePlace(const ContentStore::Key& place, const std::span<const StoredTile> tiles) {
    std::vector<std::byte> bytes;
    append(bytes, std::uint64_t{ tiles.size() });
    for (const StoredTile& tile : tiles) {
        append(bytes, PlacedTile{ .mKey = tile.mKey, .mSize = tile.mMesh.getBytes().size() });
    }
    for (const StoredTile& tile : tiles) {
        append(bytes, tile.mMesh.getBytes());
    }
    write(place, sPlaceKind, pack(bytes));
}

std::optional<ContentStore::Key> TileStore::findPlace(const ContentStore::Key& tile) const {
    const auto indexed = std::ranges::lower_bound(mIndex, tile, {}, &IndexedTile::mKey);
    return indexed != mIndex.end() && indexed->mKey == tile ? std::optional(mPlaces[indexed->mPlace]) : std::nullopt;
}

TilePack TileStore::readPlace(const ContentStore::Key& place) {
    Misc::ByteBuffer payload;
    if (!mStore.read(place, sPlaceKind, sVersion, payload)) {
        return TilePack();
    }
    if (const std::optional<std::vector<std::byte>> bytes = unpack(payload); bytes.has_value()) {
        if (std::optional<std::vector<StoredTile>> tiles = parsePlace(*bytes)) {
            return TilePack(std::move(*tiles));
        }
    }
    mStore.discard(place, sPlaceKind);
    return TilePack();
}

std::optional<TileMesh> TileStore::readTile(const ContentStore::Key& tile) {
    Misc::ByteBuffer payload;
    if (!mStore.read(tile, sTileKind, sVersion, payload)) {
        return std::nullopt;
    }
    if (const std::optional<std::vector<std::byte>> bytes = unpack(payload); bytes.has_value()) {
        if (std::optional<TileMesh> mesh = TileMesh::parse(Misc::ByteBuffer(bytes->begin(), bytes->end()))) {
            return mesh;
        }
    }
    mStore.discard(tile, sTileKind);
    return std::nullopt;
}

void TileStore::write(const ContentStore::Key& key, const TileMesh& mesh) {
    const std::span<const std::byte> bytes = mesh.getBytes();
    write(key, sTileKind, pack(std::vector<std::byte>(bytes.begin(), bytes.end())));
}

void TileStore::write(const ContentStore::Key& key, const std::uint32_t kind, Misc::ByteBuffer payload) {
    mStore.write(
        ContentStore::Filed{
            .mKey = key, .mKind = kind, .mVersion = sVersion, .mPayload = std::move(payload), .mSegmentEnds = {} }
    );
}

void TileStore::flush() {
    mStore.flush();
}

std::size_t TileStore::flushFor(const std::chrono::milliseconds patience) {
    return mStore.flushFor(patience);
}

ContentStore::Stats TileStore::getStats() {
    return mStore.getStats();
}
} // namespace Nav
