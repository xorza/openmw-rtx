#include "tilestore.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <optional>
#include <span>
#include <utility>

#include <components/common/bytes/bytebuffer.hpp>
#include <components/debug/debuglog.hpp>

#include "compression.hpp"

namespace Nav {
namespace {
/// What the store's entries are: one tile, all the tiles of a place, and where the tiles of a content's places are.
constexpr std::uint32_t sTileKind = 0;
constexpr std::uint32_t sPlaceKind = 1;
constexpr std::uint32_t sIndexKind = 2;

constexpr std::array<std::uint32_t, 3> sVersions{ TileStore::sVersion, TileStore::sVersion, TileStore::sVersion };
constexpr ContentStore::Policy sPolicy{ .mVersions = sVersions };

std::optional<ByteBuffer> unpack(const std::span<const std::byte> payload) {
    try {
        return Nav::decompress(payload);
    } catch (const std::exception& e) {
        Log(Debug::Warning) << "Stored navmesh tiles could not be read, and are made again: " << e.what();
        return std::nullopt;
    }
}
} // namespace

TileStore::TileStore(Threads::ThreadSystem& threads, Disk::FileSystem& disk, const std::filesystem::path& directory)
    : mStore(threads, disk, directory, sPolicy) {}

std::optional<PlaceIndex> TileStore::readIndex(const ContentStore::Key& content) {
    ByteBuffer payload;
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
    write(place, sPlaceKind, Nav::compress(TilePack::serialize(tiles)));
}

TilePack TileStore::readPlace(const ContentStore::Key& place) {
    ByteBuffer payload;
    if (!mStore.read(place, sPlaceKind, sVersion, payload)) {
        return TilePack();
    }
    if (const std::optional<ByteBuffer> bytes = unpack(payload); bytes.has_value()) {
        if (std::optional<TilePack> pack = TilePack::parse(*bytes)) {
            return std::move(*pack);
        }
    }
    mStore.discard(place, sPlaceKind);
    return TilePack();
}

std::optional<TileMesh> TileStore::readTile(const ContentStore::Key& tile) {
    ByteBuffer payload;
    if (!mStore.read(tile, sTileKind, sVersion, payload)) {
        return std::nullopt;
    }
    if (std::optional<ByteBuffer> bytes = unpack(payload); bytes.has_value()) {
        if (std::optional<TileMesh> mesh = TileMesh::parse(std::move(*bytes))) {
            return mesh;
        }
    }
    mStore.discard(tile, sTileKind);
    return std::nullopt;
}

void TileStore::write(const ContentStore::Key& key, const TileBlock mesh) {
    write(key, sTileKind, Nav::compress(mesh.getBytes()));
}

void TileStore::write(const ContentStore::Key& key, const std::uint32_t kind, ByteBuffer payload) {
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
