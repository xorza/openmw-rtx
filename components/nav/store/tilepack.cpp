#include "tilepack.hpp"

#include <algorithm>
#include <cstring>
#include <functional>
#include <type_traits>
#include <utility>

#include <components/common/bytes/align.hpp>
#include <components/common/bytes/valuebytes.hpp>

namespace Nav {
namespace {
struct PlacedTile {
    ContentStore::Key mKey;
    std::uint64_t mSize = 0;
};

static_assert(std::has_unique_object_representations_v<PlacedTile>);
} // namespace

TilePack::TilePack(const ContentStore::Key& key, TileMesh mesh)
    : mTiles{ Entry{ .mKey = key, .mMesh = TileBlock(mesh) } }
    , mBytes(std::move(mesh).takeBytes()) {}

ByteBuffer TilePack::serialize(const std::span<const StoredTile> tiles) {
    std::size_t size = sizeof(std::uint64_t) + tiles.size() * sizeof(PlacedTile);
    for (const StoredTile& tile : tiles) {
        size += tile.mMesh.getBytes().size();
    }
    ByteBuffer bytes;
    bytes.reserve(size);
    Common::putValue(bytes, std::uint64_t{ tiles.size() });
    for (const StoredTile& tile : tiles) {
        const PlacedTile placed{ .mKey = tile.mKey, .mSize = tile.mMesh.getBytes().size() };
        Common::putValues(bytes, std::span(&placed, 1));
    }
    for (const StoredTile& tile : tiles) {
        Common::putValues(bytes, tile.mMesh.getBytes());
    }
    return bytes;
}

std::optional<TilePack> TilePack::parse(std::span<const std::byte> bytes) {
    std::uint64_t count = 0;
    std::span<const std::byte> table;
    if (!Common::takeValue(bytes, count) || count > bytes.size() / sizeof(PlacedTile)
        || !Common::takeBytes(bytes, count * sizeof(PlacedTile), table)) {
        return std::nullopt;
    }

    // Meshes are packed without padding on disk. Leave room for every alignment gap before borrowing any bytes.
    TilePack pack;
    pack.mTiles.reserve(count);
    const std::size_t gaps = count == 0 ? 0 : count - 1;
    pack.mBytes.resize(bytes.size() + gaps * (TileBlock::sAlignment - 1));
    std::size_t offset = 0;
    for (std::size_t i = 0; i < count; ++i) {
        PlacedTile tile;
        std::memcpy(&tile, table.data() + i * sizeof(PlacedTile), sizeof(PlacedTile));
        std::span<const std::byte> block;
        if (!Common::takeBytes(bytes, tile.mSize, block) || block.empty()) {
            return std::nullopt;
        }
        offset = Common::alignUp(offset, TileBlock::sAlignment);
        const auto aligned = std::span(pack.mBytes).subspan(offset, block.size());
        std::memcpy(aligned.data(), block.data(), block.size());
        const auto mesh = TileBlock::parse(aligned);
        if (!mesh.has_value()) {
            return std::nullopt;
        }
        pack.mTiles.push_back({ .mKey = tile.mKey, .mMesh = *mesh });
        offset += block.size();
    }
    if (!bytes.empty()) {
        return std::nullopt;
    }
    std::ranges::sort(pack.mTiles, {}, &Entry::mKey);
    if (std::ranges::adjacent_find(pack.mTiles, std::equal_to{}, &Entry::mKey) != pack.mTiles.end()) {
        return std::nullopt;
    }
    return pack;
}

const TileBlock* TilePack::find(const ContentStore::Key& tile) const {
    const auto found = std::ranges::lower_bound(mTiles, tile, {}, &Entry::mKey);
    return found != mTiles.end() && found->mKey == tile ? &found->mMesh : nullptr;
}

std::uint64_t TilePack::getHeldBytes() const {
    return sizeof(TilePack) + mTiles.capacity() * sizeof(Entry) + mBytes.capacity();
}
} // namespace Nav
