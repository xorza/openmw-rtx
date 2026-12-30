#include "navmeshtilestore.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <exception>
#include <optional>
#include <span>
#include <vector>

#include <components/debug/debuglog.hpp>
#include <components/misc/bytebuffer.hpp>
#include <components/misc/compression.hpp>
#include <components/nav/tile/tilemesh.hpp>

namespace Nav {
namespace {
/// The store's one kind: a tile.
constexpr std::uint32_t sTileKind = 0;

constexpr std::array<std::uint32_t, 1> sTileVersions{ NavMeshTileStore::sVersion };
constexpr ContentStore::Policy sTilePolicy{ .mVersions = sTileVersions };

/// The most an LZ4 block expands by: a literal run of one byte and a match of 255 at a time.
constexpr std::size_t sLz4ExpansionMost = 255;
} // namespace

NavMeshTileStore::NavMeshTileStore(const std::filesystem::path& directory)
    : mStore(directory, sTilePolicy) {}

std::optional<TileMesh> NavMeshTileStore::read(const ContentStore::Key& key) {
    Misc::ByteBuffer payload;
    if (!mStore.read(key, sTileKind, sVersion, payload)) {
        return std::nullopt;
    }

    // The payload is what this store wrote, its digest checked, so a payload that does not read is one a
    // fault in this code wrote: discarded, and the tile made again in its place. **The size it states is
    // bounded before it is allocated for**: `Misc::compress` writes it ahead of the LZ4 block, and LZ4
    // expands a block at most 255 times, so a payload that states more is no tile, where an allocation of
    // what a fault wrote there failed or ended the process.
    const bool plausible = [&] {
        std::size_t stated = 0;
        if (payload.size() <= sizeof(stated)) {
            return false;
        }
        std::memcpy(&stated, payload.data(), sizeof(stated));
        return stated <= (payload.size() - sizeof(stated)) * sLz4ExpansionMost;
    }();
    if (plausible) {
        try {
            const std::vector<std::byte> bytes
                = Misc::decompress(std::vector<std::byte>(payload.begin(), payload.end()));
            if (std::optional<TileMesh> mesh = TileMesh::parse(Misc::ByteBuffer(bytes.begin(), bytes.end()))) {
                return mesh;
            }
        } catch (const std::exception& e) {
            Log(Debug::Warning) << "A stored navmesh tile could not be read, and is made again: " << e.what();
        }
    }
    mStore.discard(key, sTileKind);
    return std::nullopt;
}

bool NavMeshTileStore::holds(const ContentStore::Key& key) {
    return mStore.holds(key, sTileKind);
}

void NavMeshTileStore::write(const ContentStore::Key& key, const TileMesh& mesh) {
    const std::span<const std::byte> bytes = mesh.getBytes();
    const std::vector<std::byte> packed = Misc::compress(std::vector<std::byte>(bytes.begin(), bytes.end()));
    mStore.write(
        ContentStore::Filed{ .mKey = key,
            .mKind = sTileKind,
            .mVersion = sVersion,
            .mPayload = Misc::ByteBuffer(packed.begin(), packed.end()),
            .mSegmentEnds = {} }
    );
}

void NavMeshTileStore::flush() {
    mStore.flush();
}

ContentStore::Stats NavMeshTileStore::getStats() {
    return mStore.getStats();
}
} // namespace Nav
