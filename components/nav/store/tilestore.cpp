#include "tilestore.hpp"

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
#include <components/misc/valuebytes.hpp>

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

std::optional<std::vector<StoredTile>> parsePlace(std::span<const std::byte> bytes) {
    std::uint64_t count = 0;
    std::vector<PlacedTile> placed;
    if (!Misc::takeValue(bytes, count) || !Misc::takeValues(bytes, count, placed)) {
        return std::nullopt;
    }
    std::vector<StoredTile> tiles;
    tiles.reserve(placed.size());
    for (const PlacedTile& tile : placed) {
        std::span<const std::byte> block;
        if (!Misc::takeBytes(bytes, tile.mSize, block)) {
            return std::nullopt;
        }
        std::optional<TileMesh> mesh = TileMesh::parse(Misc::ByteBuffer(block.begin(), block.end()));
        if (!mesh.has_value()) {
            return std::nullopt;
        }
        tiles.push_back({ .mKey = tile.mKey, .mMesh = std::move(*mesh) });
    }
    return bytes.empty() ? std::optional(std::move(tiles)) : std::nullopt;
}
} // namespace

TileStore::TileStore(const std::filesystem::path& directory)
    : mStore(directory, sPolicy) {}

std::optional<PlaceIndex> TileStore::readIndex(const ContentStore::Key& content) {
    Misc::ByteBuffer payload;
    if (!mStore.read(content, sIndexKind, sVersion, payload)) {
        return std::nullopt;
    }
    std::optional<PlaceIndex> places = PlaceIndex::parse(payload);
    if (!places.has_value()) {
        mStore.discard(content, sIndexKind);
    }
    return places;
}

void TileStore::writeIndex(const ContentStore::Key& content, const PlaceIndex& places) {
    // Keys, which do not pack.
    write(content, sIndexKind, places.getBytes());
}

bool TileStore::holdsPlace(const ContentStore::Key& place) {
    return mStore.holds(place, sPlaceKind);
}

void TileStore::writePlace(const ContentStore::Key& place, const std::span<const StoredTile> tiles) {
    std::vector<std::byte> bytes;
    Misc::putValue(bytes, std::uint64_t{ tiles.size() });
    std::vector<PlacedTile> placed;
    placed.reserve(tiles.size());
    for (const StoredTile& tile : tiles) {
        placed.push_back({ .mKey = tile.mKey, .mSize = tile.mMesh.getBytes().size() });
    }
    Misc::putValues(bytes, std::span<const PlacedTile>(placed));
    for (const StoredTile& tile : tiles) {
        Misc::putValues(bytes, tile.mMesh.getBytes());
    }
    write(place, sPlaceKind, pack(bytes));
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
