#include "tilecorpus.hpp"

#include <array>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <type_traits>

#include <components/common/bytes/bytebuffer.hpp>
#include <components/common/bytes/valuebytes.hpp>
#include <components/common/hash/digestwords.hpp>
#include <components/common/hash/hashstate.hpp>
#include <components/disk/filesystem.hpp>
#include <components/nav/types/areatype.hpp>
#include <components/nav/types/link.hpp>

namespace Nav {
namespace {
constexpr std::array<char, 8> sMagic{ 'n', 'a', 'v', 't', 'i', 'l', 'e', 's' };

/// Goes up with the form below.
constexpr std::uint32_t sForm = 2;

struct Header {
    std::array<char, 8> mMagic{};
    std::uint32_t mForm = 0;
    std::uint32_t mTiles = 0;

    /// Of all that follows.
    DigestWords mDigest{};
};

static_assert(std::has_unique_object_representations_v<Header>);

DigestWords digest(const std::span<const std::byte> bytes) {
    HashState state;
    state.add(bytes);
    return state.getWords();
}

template <class T>
void putAll(std::vector<std::byte>& into, const std::vector<T>& values) {
    Common::putRun(into, std::span<const T>(values));
}

/// A link as it is filed: `Link` has padding after its area, whose bytes are whatever the memory held.
struct FiledLink {
    std::array<float, 6> mEnds{};
    std::uint32_t mArea = 0;
};

static_assert(sizeof(FiledLink) == 7 * sizeof(float));
static_assert(sizeof(WaterPlane) == 5 * sizeof(float));
static_assert(std::has_unique_object_representations_v<AgentVoxels>);

FiledLink file(const Link& link) {
    return FiledLink{ .mEnds
        = { link.mStart.x(), link.mStart.y(), link.mStart.z(), link.mEnd.x(), link.mEnd.y(), link.mEnd.z() },
        .mArea = link.mArea };
}

Link unfile(const FiledLink& filed) {
    const std::array<float, 6>& ends = filed.mEnds;
    return Link{ .mStart = osg::Vec3f(ends[0], ends[1], ends[2]),
        .mEnd = osg::Vec3f(ends[3], ends[4], ends[5]),
        .mArea = static_cast<AreaType>(filed.mArea) };
}

bool takeTile(std::span<const std::byte>& from, CorpusTile& tile) {
    TileGeometry& geometry = tile.mGeometry;
    std::vector<FiledLink> links;
    if (!Common::takeRun(from, geometry.mVertices) || !Common::takeRun(from, geometry.mIndices)
        || !Common::takeRun(from, geometry.mAreas) || !Common::takeValue(from, geometry.mLandTriangles)
        || !Common::takeRun(from, geometry.mWater) || !Common::takeRun(from, links)
        || !Common::takeRun(from, tile.mSizes)) {
        return false;
    }
    geometry.mLinks.reserve(links.size());
    for (const FiledLink& link : links) {
        geometry.mLinks.push_back(unfile(link));
    }
    return true;
}
} // namespace

bool isInCorpus(const ContentStore::Key& key, const std::uint32_t every) {
    assert(every != 0);
    return key.mHash[1] % every == 0;
}

Result<void, Platform::IoError> writeCorpus(
    Disk::FileSystem& disk,
    const std::filesystem::path& path,
    const std::span<const CorpusTile> tiles
) {
    std::vector<std::byte> bytes;
    std::vector<FiledLink> links;
    for (const CorpusTile& tile : tiles) {
        const TileGeometry& geometry = tile.mGeometry;
        assert(!geometry.mHoldsMoved);
        links.clear();
        for (const Link& link : geometry.mLinks) {
            links.push_back(file(link));
        }
        putAll(bytes, geometry.mVertices);
        putAll(bytes, geometry.mIndices);
        putAll(bytes, geometry.mAreas);
        Common::putValue(bytes, geometry.mLandTriangles);
        putAll(bytes, geometry.mWater);
        putAll(bytes, links);
        putAll(bytes, tile.mSizes);
    }
    const Header header{
        .mMagic = sMagic, .mForm = sForm, .mTiles = static_cast<std::uint32_t>(tiles.size()), .mDigest = digest(bytes)
    };
    const std::array parts{ std::as_bytes(std::span(&header, 1)), std::span<const std::byte>(bytes) };
    return disk.writeWhole(path, parts, Platform::Durability::Whole);
}

Result<std::vector<CorpusTile>, CorpusError> readCorpus(Disk::FileSystem& disk, const std::filesystem::path& path) {
    ByteBuffer bytes;
    if (!disk.readWhole(path, bytes, Platform::sUnbounded).isOk()) {
        return Err{ CorpusError::Unreadable };
    }
    Header header;
    if (bytes.size() < sizeof(header)) {
        return Err{ CorpusError::Unknown };
    }
    std::memcpy(&header, bytes.data(), sizeof(header));
    if (header.mMagic != sMagic || header.mForm != sForm) {
        return Err{ CorpusError::Unknown };
    }
    std::span<const std::byte> payload = std::span<const std::byte>(bytes).subspan(sizeof(header));
    if (digest(payload) != header.mDigest) {
        return Err{ CorpusError::Damaged };
    }

    std::vector<CorpusTile> tiles;
    for (std::uint32_t i = 0; i < header.mTiles; ++i) {
        if (!takeTile(payload, tiles.emplace_back())) {
            return Err{ CorpusError::Damaged };
        }
    }
    if (!payload.empty()) {
        return Err{ CorpusError::Damaged };
    }
    return tiles;
}
} // namespace Nav
