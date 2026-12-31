#include "tilecorpus.hpp"

#include <array>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <type_traits>

#include <components/misc/bytebuffer.hpp>
#include <components/misc/digestwords.hpp>
#include <components/misc/hashstate.hpp>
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
    Misc::DigestWords mDigest{};
};

static_assert(std::has_unique_object_representations_v<Header>);

Misc::DigestWords digest(const std::span<const std::byte> bytes) {
    Misc::HashState state;
    state.add(bytes);
    return state.getWords();
}

class Writer {
public:
    template <class T>
    void put(const std::vector<T>& values) {
        static_assert(std::is_trivially_copyable_v<T>);
        put(static_cast<std::uint32_t>(values.size()));
        append(std::as_bytes(std::span(values)));
    }

    void put(const std::uint32_t value) { append(std::as_bytes(std::span(&value, 1))); }

    std::span<const std::byte> getBytes() const { return mBytes; }

private:
    std::vector<std::byte> mBytes;

    void append(const std::span<const std::byte> bytes) { mBytes.insert(mBytes.end(), bytes.begin(), bytes.end()); }
};

/// Takes back what a `Writer` put, or answers that it is not there.
class Reader {
public:
    explicit Reader(const std::span<const std::byte> bytes)
        : mBytes(bytes) {}

    template <class T>
    bool take(std::vector<T>& values) {
        std::uint32_t count = 0;
        if (!take(count) || count > mBytes.size() / sizeof(T)) {
            return false;
        }
        values.resize(count);
        if (count != 0) {
            std::memcpy(values.data(), mBytes.data(), count * sizeof(T));
        }
        mBytes = mBytes.subspan(count * sizeof(T));
        return true;
    }

    bool take(std::uint32_t& value) {
        if (mBytes.size() < sizeof(value)) {
            return false;
        }
        std::memcpy(&value, mBytes.data(), sizeof(value));
        mBytes = mBytes.subspan(sizeof(value));
        return true;
    }

    bool isEnd() const { return mBytes.empty(); }

private:
    std::span<const std::byte> mBytes;
};

/// A link as it is filed: `Link` has padding after its area, whose bytes are whatever the memory held.
struct FiledLink {
    std::array<float, 6> mEnds{};
    std::uint32_t mArea = 0;
};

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

bool takeTile(Reader& reader, CorpusTile& tile) {
    TileGeometry& geometry = tile.mGeometry;
    std::vector<FiledLink> links;
    if (!reader.take(geometry.mVertices) || !reader.take(geometry.mIndices) || !reader.take(geometry.mAreas)
        || !reader.take(geometry.mLandTriangles) || !reader.take(geometry.mWater) || !reader.take(links)
        || !reader.take(tile.mSizes)) {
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
    const std::filesystem::path& path,
    const std::span<const CorpusTile> tiles
) {
    Writer writer;
    std::vector<FiledLink> links;
    for (const CorpusTile& tile : tiles) {
        const TileGeometry& geometry = tile.mGeometry;
        assert(!geometry.mHoldsMoved);
        links.clear();
        for (const Link& link : geometry.mLinks) {
            links.push_back(file(link));
        }
        writer.put(geometry.mVertices);
        writer.put(geometry.mIndices);
        writer.put(geometry.mAreas);
        writer.put(geometry.mLandTriangles);
        writer.put(geometry.mWater);
        writer.put(links);
        writer.put(tile.mSizes);
    }
    const Header header{ .mMagic = sMagic,
        .mForm = sForm,
        .mTiles = static_cast<std::uint32_t>(tiles.size()),
        .mDigest = digest(writer.getBytes()) };
    const std::array parts{ std::as_bytes(std::span(&header, 1)), writer.getBytes() };
    return Platform::writeWhole(path, parts, Platform::Durability::Whole);
}

Result<std::vector<CorpusTile>, CorpusError> readCorpus(const std::filesystem::path& path) {
    Misc::ByteBuffer bytes;
    if (!Platform::readWhole(path, bytes, Platform::sUnbounded).isOk()) {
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
    const std::span<const std::byte> payload = std::span<const std::byte>(bytes).subspan(sizeof(header));
    if (digest(payload) != header.mDigest) {
        return Err{ CorpusError::Damaged };
    }

    Reader reader(payload);
    std::vector<CorpusTile> tiles;
    for (std::uint32_t i = 0; i < header.mTiles; ++i) {
        if (!takeTile(reader, tiles.emplace_back())) {
            return Err{ CorpusError::Damaged };
        }
    }
    if (!reader.isEnd()) {
        return Err{ CorpusError::Damaged };
    }
    return tiles;
}
} // namespace Nav
