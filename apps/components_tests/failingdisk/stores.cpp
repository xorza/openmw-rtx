#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include <gtest/gtest.h>

#include <components/common/bytes/bytebuffer.hpp>
#include <components/contentstore/key.hpp>
#include <components/contentstore/store.hpp>
#include <components/disk/filesystem.hpp>
#include <components/nav/store/tilepack.hpp>
#include <components/nav/store/tilestore.hpp>
#include <components/nav/tile/tilemesh.hpp>
#include <components/rtx/prepare/preparationmanifest.hpp>
#include <components/threads/threadsystem.hpp>

#include "sweep.hpp"

namespace FailingDisk {
namespace {
constexpr std::array<std::uint32_t, 1> sVersions{ 1 };
constexpr ContentStore::Policy sPolicy{ .mVersions = sVersions };
constexpr std::size_t sPayload = 8192;

ContentStore::Key keyOf(const std::uint32_t number) {
    ContentStore::Digest digest("failing disk", 1);
    digest.add(std::span<const std::uint32_t>(&number, 1));
    return digest.getKey();
}

ByteBuffer payloadOf(const std::uint32_t number) {
    ByteBuffer payload;
    payload.resize(sPayload);
    for (std::size_t at = 0; at < sPayload; ++at) {
        payload[at] = static_cast<std::byte>(number + at);
    }
    return payload;
}

bool holdsSame(const ByteBuffer& one, const ByteBuffer& other) {
    return std::ranges::equal(one, other);
}

struct StoresTest : testing::Test {
    Threads::ThreadSystem mThreads{ 2 };

    void write(const std::filesystem::path& folder, const std::uint32_t number) {
        Disk::FileSystem disk;
        ContentStore::Store store(mThreads, disk, folder, sPolicy);
        store.write(
            { .mKey = keyOf(number),
                .mKind = 0,
                .mVersion = 1,
                .mPayload = payloadOf(number),
                .mSegmentEnds = { sPayload / 2, sPayload } }
        );
        store.flush();
    }

    std::optional<ByteBuffer> read(const std::filesystem::path& folder, const std::uint32_t number) {
        Disk::FileSystem disk;
        ContentStore::Store store(mThreads, disk, folder, sPolicy);
        ByteBuffer payload;
        return store.read(keyOf(number), 0, 1, payload) ? std::optional(std::move(payload)) : std::nullopt;
    }
};

/// **A session of the store that fails at any call leaves every entry whole or none**: the one that stood is there
/// after, as a failed read deletes nothing, and the one written reads as it was handed or is a miss.
TEST_F(StoresTest, aFailedSessionLosesNoEntryThatStood) {
    std::optional<ByteBuffer> found;
    std::optional<std::vector<std::byte>> segment;
    sweep(
        Work{ .mBefore = [&](const std::filesystem::path& folder) { write(folder, 1); },
            .mDo =
                [&](const std::filesystem::path& folder) {
                    Disk::FileSystem disk;
                    ContentStore::Store store(mThreads, disk, folder, sPolicy);
                    store.write(
                        { .mKey = keyOf(2),
                            .mKind = 0,
                            .mVersion = 1,
                            .mPayload = payloadOf(2),
                            .mSegmentEnds = { sPayload } }
                    );
                    store.flush();
                    ByteBuffer payload;
                    found = store.read(keyOf(1), 0, 1, payload) ? std::optional(std::move(payload)) : std::nullopt;
                    segment.reset();
                    if (std::optional<ContentStore::Opened> opened = store.open(keyOf(1), 0, 1)) {
                        std::vector<std::byte> half(sPayload / 2);
                        if (store.readSegments(*opened, 1, 1, half)) {
                            segment = std::move(half);
                        }
                    }
                },
            .mAfter =
                [&](const std::filesystem::path& folder, const bool failed, const std::string&) {
                    const ByteBuffer one = payloadOf(1);
                    const ByteBuffer two = payloadOf(2);
                    if (found.has_value() || !failed) {
                        ASSERT_TRUE(found.has_value());
                        EXPECT_TRUE(holdsSame(*found, one));
                    }
                    if (segment.has_value() || !failed) {
                        ASSERT_TRUE(segment.has_value());
                        EXPECT_TRUE(std::ranges::equal(*segment, std::span(one).subspan(sPayload / 2)));
                    }
                    const std::optional<ByteBuffer> stood = read(folder, 1);
                    ASSERT_TRUE(stood.has_value()) << "an entry went with a call that failed";
                    EXPECT_TRUE(holdsSame(*stood, one));
                    const std::optional<ByteBuffer> made = read(folder, 2);
                    if (made.has_value() || !failed) {
                        ASSERT_TRUE(made.has_value());
                        EXPECT_TRUE(holdsSame(*made, two));
                    }
                } }
    );
}

/// **The navigator's tiles are those that were written or are built again**: a tile, a place of one and the index, each
/// whole after any call failed, or not there.
TEST_F(StoresTest, aFailedSessionOfTheNavigatorLosesNoTileThatStood) {
    const Nav::TileMesh empty;
    const auto writeAll = [&](const std::filesystem::path& folder, const std::uint32_t first) {
        Disk::FileSystem disk;
        Nav::TileStore store(mThreads, disk, folder);
        store.write(keyOf(first), Nav::TileBlock(empty));
        const std::array<Nav::StoredTile, 1> tiles{ Nav::StoredTile{ .mKey = keyOf(first + 1), .mMesh = empty } };
        store.writePlace(keyOf(first + 2), tiles);
        store.flush();
        std::ignore = store.readTile(keyOf(1));
        std::ignore = store.readPlace(keyOf(3));
    };
    const auto tileAt = [&](const std::filesystem::path& folder, const std::uint32_t number) {
        Disk::FileSystem disk;
        return Nav::TileStore(mThreads, disk, folder).readTile(keyOf(number));
    };
    const auto placeHolds = [&](const std::filesystem::path& folder, const std::uint32_t place) {
        Disk::FileSystem disk;
        return Nav::TileStore(mThreads, disk, folder).readPlace(keyOf(place)).find(keyOf(place - 1)) != nullptr;
    };
    sweep(
        Work{ .mBefore = [&](const std::filesystem::path& folder) { writeAll(folder, 1); },
            .mDo = [&](const std::filesystem::path& folder) { writeAll(folder, 11); },
            .mAfter =
                [&](const std::filesystem::path& folder, const bool failed, const std::string&) {
                    EXPECT_EQ(tileAt(folder, 1), empty);
                    EXPECT_TRUE(placeHolds(folder, 3));
                    if (!failed) {
                        EXPECT_EQ(tileAt(folder, 11), empty);
                        EXPECT_TRUE(placeHolds(folder, 13));
                    }
                } }
    );
}

/// **The preparation's manifest is the old one, the new one or none**, after any call of a session failed, and never
/// one that names what was not filed: what it does not name is walked again.
TEST_F(StoresTest, aFailedSessionLeavesAManifestThatHolds) {
    constexpr std::uint64_t signature = 9;
    const auto file = [&](const std::filesystem::path& folder, const std::string& model) {
        Disk::FileSystem disk;
        ContentStore::Store store(mThreads, disk, folder, sPolicy);
        const std::filesystem::path path = store.getDirectory() / "prepared.manifest";
        Rtx::PreparationManifest manifest = Rtx::PreparationManifest::read(disk, path, signature);
        manifest.keep(model, { .mDigest = 1, .mFiles = { model } }, 10);
        store.writeBeside("prepared.manifest", manifest.serialise(signature));
        store.flush();
    };
    const auto sizeOf = [&](const std::filesystem::path& folder) {
        Disk::FileSystem disk;
        ContentStore::Store store(mThreads, disk, folder, sPolicy);
        const Rtx::PreparationManifest manifest
            = Rtx::PreparationManifest::read(disk, store.getDirectory() / "prepared.manifest", signature);
        return std::pair(manifest.entriesOf("old").size(), manifest.entriesOf("new").size());
    };
    sweep(
        Work{ .mBefore = [&](const std::filesystem::path& folder) { file(folder, "old"); },
            .mDo = [&](const std::filesystem::path& folder) { file(folder, "new"); },
            .mAfter =
                [&](const std::filesystem::path& folder, const bool failed, const std::string&) {
                    const auto [old, made] = sizeOf(folder);
                    if (!failed) {
                        EXPECT_EQ(old, 1u);
                        EXPECT_EQ(made, 1u);
                    }
                    EXPECT_GT(old + made, 0u) << "neither the old one nor a new one reads";
                } }
    );
}
} // namespace
} // namespace FailingDisk
