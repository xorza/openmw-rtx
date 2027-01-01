#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <span>
#include <vector>

#include <gtest/gtest.h>

#include <components/common/bytes/bytebuffer.hpp>
#include <components/contentstore/key.hpp>
#include <components/disk/filesystem.hpp>
#include <components/nav/corpus/tilecorpus.hpp>
#include <components/nav/store/tilekey.hpp>
#include <components/nav/types/areatype.hpp>
#include <components/platform/wholefile.hpp>
#include <components/testing/util.hpp>

#include "voxelscene.hpp"

namespace Nav::Tests {
namespace {
/// A floor under water with a door on it, for two sizes, and water alone for one.
std::vector<CorpusTile> makeTiles() {
    VoxelScene floor;
    floor.addLand({ 0, 128 }, { 0, 64 }, 0);
    floor.addFloor({ 0, 64 }, { 0, 64 }, 30);
    floor.addWater(3);
    CorpusTile first{ .mGeometry = floor.gather(0), .mSizes = { sPerson, { 9, 40, 36 } } };
    first.mGeometry.mLinks = { { .mStart = { 1, 2, 3 }, .mEnd = { 4, 5, 6 }, .mArea = AreaType_door } };
    VoxelScene water;
    water.addWater(5);
    return { first, { .mGeometry = water.gather(0), .mSizes = { sPerson } } };
}

std::filesystem::path getPath() {
    return TestingOpenMW::outputFilePathWithSubDir("tiles.bin");
}

ByteBuffer readBytes() {
    ByteBuffer bytes;
    EXPECT_TRUE(Platform::readWhole(getPath(), bytes, Platform::sUnbounded).isOk());
    return bytes;
}

CorpusError readRefused(const std::span<const std::byte> bytes) {
    Disk::FileSystem disk;
    EXPECT_TRUE(Platform::writeWhole(getPath(), bytes, Platform::Durability::Whole).isOk());
    const auto tiles = readCorpus(disk, getPath());
    EXPECT_FALSE(tiles.isOk());
    return tiles.isOk() ? CorpusError::Unreadable : tiles.error();
}

TEST(NavTileCorpusTest, aCorpusReadBackIsWhatWasWritten) {
    Disk::FileSystem disk;
    const std::vector<CorpusTile> tiles = makeTiles();
    ASSERT_TRUE(writeCorpus(disk, getPath(), tiles).isOk());
    const auto read = readCorpus(disk, getPath());
    ASSERT_TRUE(read.isOk());
    ASSERT_EQ(read.value().size(), 2u);
    for (std::size_t i = 0; i < 2; ++i) {
        const TileGeometry& wrote = tiles[i].mGeometry;
        const TileGeometry& got = read.value()[i].mGeometry;
        EXPECT_EQ(got.mLandTriangles, i == 0 ? 2u : 0u);
        // The key is made of all but the links.
        EXPECT_EQ(digestGeometry(got, makeGameSettings()), digestGeometry(wrote, makeGameSettings())) << i;
        EXPECT_EQ(read.value()[i].mSizes, tiles[i].mSizes) << i;
    }
    ASSERT_EQ(read.value()[0].mGeometry.mLinks.size(), 1u);
    const Link& link = read.value()[0].mGeometry.mLinks[0];
    EXPECT_EQ(link.mStart, osg::Vec3f(1, 2, 3));
    EXPECT_EQ(link.mEnd, osg::Vec3f(4, 5, 6));
    EXPECT_EQ(link.mArea, AreaType_door);
    EXPECT_TRUE(read.value()[1].mGeometry.mLinks.empty());

    ASSERT_TRUE(writeCorpus(disk, getPath(), {}).isOk());
    const auto none = readCorpus(disk, getPath());
    ASSERT_TRUE(none.isOk());
    EXPECT_TRUE(none.value().empty());
}

/// **A corpus's file stays as it is under one form**, a digest of the whole of it: a corpus is measured against by
/// builds other than the one that wrote it.
TEST(NavTileCorpusTest, aCorpusIsTheSameBytesUnderOneForm) {
    Disk::FileSystem disk;
    ASSERT_TRUE(writeCorpus(disk, getPath(), makeTiles()).isOk());
    const ByteBuffer bytes = readBytes();
    ContentStore::Digest digest("bytes", 0);
    digest.add(std::span<const std::byte>(bytes));
    EXPECT_EQ(digest.getKey().mHash[0], 0xb00a5262129fc893u);
}

TEST(NavTileCorpusTest, whatIsNoWholeCorpusIsRefused) {
    Disk::FileSystem disk;
    const auto missing = readCorpus(disk, getPath() / "missing");
    ASSERT_FALSE(missing.isOk());
    EXPECT_EQ(missing.error(), CorpusError::Unreadable);

    ASSERT_TRUE(writeCorpus(disk, getPath(), makeTiles()).isOk());
    const ByteBuffer whole = readBytes();
    EXPECT_EQ(readRefused(std::span(whole).first(0)), CorpusError::Unknown);
    EXPECT_EQ(readRefused(std::span(whole).first(31)), CorpusError::Unknown) << "under a header";
    EXPECT_EQ(readRefused(std::span(whole).first(32)), CorpusError::Damaged) << "a header alone";
    EXPECT_EQ(readRefused(std::span(whole).first(whole.size() - 1)), CorpusError::Damaged);

    const auto change = [&](const std::size_t at) {
        ByteBuffer bytes = whole;
        bytes[at] ^= std::byte{ 1 };
        return readRefused(bytes);
    };
    EXPECT_EQ(change(0), CorpusError::Unknown) << "another file";
    EXPECT_EQ(change(8), CorpusError::Unknown) << "another form";
    EXPECT_EQ(change(12), CorpusError::Damaged) << "a count its tiles don't come to";
    EXPECT_EQ(change(whole.size() / 2), CorpusError::Damaged);
}

/// One in N of 100,000 keys spread as a hash's are, the same ones each time, and all of them at one in one.
TEST(NavTileCorpusTest, aCorpusTakesOneGroundInNByItsKey) {
    // Both words identify the workload. A tile format change must also leave the water in the one-in-two sample.
    const auto tiles = makeTiles();
    const ContentStore::Key floor = digestGeometry(tiles.front().mGeometry, makeGameSettings());
    EXPECT_EQ(floor.mHash[0], 0x21de73351a7abb47u);
    EXPECT_EQ(floor.mHash[1], 0xc6a361883db4d65bu);
    EXPECT_FALSE(isInCorpus(floor, 2));
    EXPECT_TRUE(isInCorpus(digestGeometry(tiles.back().mGeometry, makeGameSettings()), 2));

    std::size_t taken = 0;
    for (std::uint32_t i = 0; i < 100'000; ++i) {
        ContentStore::Digest digest("corpus", 1);
        digest.add(i);
        const ContentStore::Key key = digest.getKey();
        EXPECT_TRUE(isInCorpus(key, 1));
        taken += isInCorpus(key, 100) ? 1 : 0;
    }
    EXPECT_NEAR(static_cast<double>(taken), 1000, 100) << "three standard deviations";
    EXPECT_TRUE(isInCorpus(ContentStore::Key{ .mHash = { 7, 200 } }, 100));
    EXPECT_FALSE(isInCorpus(ContentStore::Key{ .mHash = { 200, 201 } }, 100));
}
} // namespace
} // namespace Nav::Tests
