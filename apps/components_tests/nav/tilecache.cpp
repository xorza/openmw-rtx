#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include <gtest/gtest.h>

#include <components/contentstore/key.hpp>
#include <components/contentstore/store.hpp>
#include <components/disk/filesystem.hpp>
#include <components/nav/store/placeindex.hpp>
#include <components/nav/store/tilecache.hpp>
#include <components/nav/store/tilepack.hpp>
#include <components/nav/store/tilestore.hpp>
#include <components/nav/tile/tilemesh.hpp>
#include <components/nav/types/areatype.hpp>
#include <components/nav/types/voxelcorner.hpp>
#include <components/resource/budgetedobjectcache.hpp>
#include <components/resource/cachebudget.hpp>
#include <components/testing/allocations.hpp>
#include <components/testing/util.hpp>
#include <components/threads/threadsystem.hpp>

namespace Nav {
namespace {
/// A tile of `polygons` triangles, each at the height `height`: two heights make two tiles of one size.
TileMesh makeMesh(const std::size_t polygons, const float height) {
    const std::vector<std::array<std::uint8_t, 2>> detailMeshes(polygons, { 0, 1 });
    std::vector<std::uint16_t> corners;
    corners.reserve(polygons * 2 * TileMesh::sPolygonVertices);
    std::vector<std::uint8_t> detailTriangles;
    detailTriangles.reserve(4 * polygons);
    for (std::size_t i = 0; i < polygons; ++i) {
        detailTriangles.insert(detailTriangles.end(), { 0, 1, 2, 0 });
        corners.insert(corners.end(), { 0, 1, 2 });
        corners.insert(corners.end(), 2 * TileMesh::sPolygonVertices - 3, TileMesh::sNoVertex);
    }
    const std::vector<VoxelCorner> vertices{ {}, { .mColumn = 5 }, { .mRow = 5 } };
    const std::vector<std::uint8_t> areas(polygons, AreaType_ground);
    return TileMesh(
        TileMeshView{ .mMinHeight = height,
            .mMaxHeight = height,
            .mDetailMeshes = detailMeshes,
            .mDetailVertices = {},
            .mVertices = vertices,
            .mPolygons = corners,
            .mAreas = areas,
            .mDetailTriangles = detailTriangles }
    );
}

ContentStore::Key makeKey(const std::uint64_t first, const std::uint64_t second = 0) {
    return ContentStore::Key{ .mHash = { first, second } };
}

/// A 24-byte header and three shared corners, then counts, polygon, area and one triangle per polygon.
constexpr std::uint64_t getPackSize(const std::uint64_t tiles) {
    constexpr std::uint64_t meshSize = 24 + 3 * sizeof(VoxelCorner) + 3 * (2 + 24 + 1 + 4);
    const std::uint64_t gaps = tiles == 0 ? 0 : tiles - 1;
    return sizeof(TilePack) + tiles * (sizeof(ContentStore::Key) + sizeof(TileBlock) + meshSize)
        + gaps * (TileBlock::sAlignment - 1);
}

/// A place of two tiles, under the key 100, and what is asked of it.
struct NavTileCacheTest : testing::Test {
    const TileMesh mMesh = makeMesh(3, 1);
    const TileMesh mOther = makeMesh(3, 2);
    const ContentStore::Key mPlace = makeKey(100);
    const std::filesystem::path mFolder = TestingOpenMW::currentTestDirPath() / "navmesh";
    Resource::CacheBudget mBudget{ Resource::CacheBudget::sUnbounded };

    void writePlace(TileStore& store) const {
        const std::vector<StoredTile> tiles{ { .mKey = makeKey(5), .mMesh = mMesh },
            { .mKey = makeKey(3), .mMesh = mOther } };
        store.writePlace(mPlace, tiles);
        store.flush();
    }

    PlaceIndex makeIndex() const {
        return PlaceIndex(std::vector<StoredPlace>{ { .mKey = mPlace, .mTiles = { makeKey(3), makeKey(5) } } });
    }
};

/// Each word of a key tells two tiles apart, whatever order they came in.
TEST(NavTilePackTest, aTileIsFoundByItsWholeKey) {
    std::vector<StoredTile> tiles;
    tiles.push_back({ .mKey = makeKey(2, 1), .mMesh = makeMesh(3, 1) });
    tiles.push_back({ .mKey = makeKey(1, 2), .mMesh = makeMesh(3, 2) });
    tiles.push_back({ .mKey = makeKey(1, 1), .mMesh = TileMesh() });
    const auto bytes = TilePack::serialize(tiles);
    std::optional<TilePack> decoded;
    EXPECT_EQ(TestingOpenMW::allocationsIn([&] { decoded = TilePack::parse(bytes); }), 2u)
        << "one index and one buffer";
    ASSERT_TRUE(decoded.has_value());
    const TilePack pack = std::move(*decoded);
    ASSERT_NE(pack.find(makeKey(2, 1)), nullptr);
    EXPECT_EQ(*pack.find(makeKey(2, 1)), TileBlock(makeMesh(3, 1)));
    ASSERT_NE(pack.find(makeKey(1, 2)), nullptr);
    EXPECT_EQ(*pack.find(makeKey(1, 2)), TileBlock(makeMesh(3, 2)));
    ASSERT_NE(pack.find(makeKey(1, 1)), nullptr);
    EXPECT_TRUE(pack.find(makeKey(1, 1))->isEmpty());
    EXPECT_EQ(pack.find(makeKey(2, 2)), nullptr);
    EXPECT_EQ(TilePack().find(makeKey(1, 1)), nullptr);
    const auto empty = TilePack::parse(TilePack::serialize({}));
    ASSERT_TRUE(empty.has_value());
    EXPECT_EQ(empty->getHeldBytes(), getPackSize(0));
}

/// **A second tile of a place reads no file**, and what the cache held leaves the budget with it.
TEST_F(NavTileCacheTest, aPlaceIsReadOnceForAllItsTiles) {
    Threads::ThreadSystem threads(2);
    Disk::FileSystem disk;
    TileStore store(threads, disk, mFolder);
    writePlace(store);
    {
        TileCache cache(&store, mBudget, makeIndex());
        const std::shared_ptr<const TileBlock> first = cache.find(makeKey(5));
        const std::shared_ptr<const TileBlock> second = cache.find(makeKey(3));
        ASSERT_NE(first, nullptr);
        ASSERT_NE(second, nullptr);
        EXPECT_EQ(*first, TileBlock(mMesh));
        EXPECT_EQ(*second, TileBlock(mOther));
        EXPECT_FALSE(first.owner_before(second) || second.owner_before(first)) << "one pack";
        EXPECT_EQ(store.getStats().mFound, 1u);
        EXPECT_EQ(store.getStats().mMissed, 0u);

        EXPECT_EQ(cache.find(makeKey(4)), nullptr);
        const TileCacheStats stats = cache.getStats();
        EXPECT_EQ(stats.mAsked, 3u);
        EXPECT_EQ(stats.mFound, 2u);
        EXPECT_EQ(stats.mBuilt, 0u);
        EXPECT_EQ(stats.mPacks.mSize, 1u);
        EXPECT_EQ(stats.mPacks.mBytes, getPackSize(2));
        EXPECT_EQ(mBudget.getHeld(), getPackSize(2));
    }
    EXPECT_EQ(mBudget.getHeld(), 0u);
}

/// **A place whose file went, or that lacks the tile, is read once**, and its tile is then play's own: kept, and read
/// off a file of its own in the next session.
TEST_F(NavTileCacheTest, aPlaceThatDoesNotAnswerIsReadOnceAndLeftToPlay) {
    Threads::ThreadSystem threads(2);
    Disk::FileSystem disk;
    for (const bool isGone : { true, false }) {
        SCOPED_TRACE(isGone);
        const std::filesystem::path folder = mFolder / (isGone ? "gone" : "lacking");
        {
            TileStore store(threads, disk, folder);
            if (!isGone) {
                store.writePlace(mPlace, std::vector<StoredTile>{ { .mKey = makeKey(4), .mMesh = mOther } });
            }
            store.flush();
            TileCache cache(&store, mBudget, makeIndex());
            EXPECT_EQ(cache.find(makeKey(3)), nullptr);
            const ContentStore::Stats before = store.getStats();
            EXPECT_EQ(cache.find(makeKey(5)), nullptr);
            // The tile's own file is looked for, and the place's not again.
            const ContentStore::Stats asked = store.getStats().since(before);
            EXPECT_EQ(asked.mFound, 0u);
            EXPECT_EQ(asked.mMissed, 1u);

            cache.keep(makeKey(3), mMesh);
            const std::shared_ptr<const TileBlock> kept = cache.find(makeKey(3));
            ASSERT_NE(kept, nullptr);
            EXPECT_EQ(*kept, TileBlock(mMesh));
            EXPECT_EQ(cache.getStats().mBuilt, 1u);
            store.flush();
        }

        TileStore store(threads, disk, folder);
        const ContentStore::Stats before = store.getStats();
        TileCache cache(&store, mBudget, makeIndex());
        for (std::size_t asked = 0; asked < 2; ++asked) {
            const std::shared_ptr<const TileBlock> read = cache.find(makeKey(3));
            ASSERT_NE(read, nullptr);
            EXPECT_EQ(*read, TileBlock(mMesh));
            // The tile's file, and the place's where it stands.
            EXPECT_EQ(store.getStats().since(before).mFound, isGone ? 1u : 2u) << asked;
        }
    }
}

/// A key goes on naming the tile it named first, and with no store a tile is kept in memory alone.
TEST_F(NavTileCacheTest, aTileOfPlaysOwnIsKeptWithoutAStore) {
    TileCache cache(nullptr, mBudget);
    EXPECT_EQ(cache.find(makeKey(3)), nullptr);
    cache.keep(makeKey(3), mMesh);
    cache.keep(makeKey(3), mOther);
    const std::shared_ptr<const TileBlock> kept = cache.find(makeKey(3));
    ASSERT_NE(kept, nullptr);
    EXPECT_EQ(*kept, TileBlock(mMesh));
    EXPECT_EQ(mBudget.getHeld(), getPackSize(1));
    EXPECT_EQ(cache.getStats().mPacks.mSize, 1u);
}

/// **A pack goes before a model used earlier**, the one used longest ago first and never one in use. Once no pack is
/// left to go, the model does.
TEST_F(NavTileCacheTest, navigationGoesBeforeAModelUsedEarlier) {
    constexpr std::uint64_t modelBytes = 10;
    Resource::CacheBudget budget(2 * getPackSize(1) + modelBytes);
    Resource::BudgetedObjectCache<std::int32_t, std::shared_ptr<const std::int32_t>> models(budget);
    models.getOrLoad(1, [&] {
        return Resource::Loaded<std::shared_ptr<const std::int32_t>>{ .mValue = std::make_shared<const std::int32_t>(7),
            .mBytes = modelBytes };
    });
    TileCache cache(nullptr, budget);
    cache.keep(makeKey(1), mMesh);
    cache.keep(makeKey(2), mMesh);
    ASSERT_NE(cache.find(makeKey(1)), nullptr);
    cache.keep(makeKey(3), mMesh);

    EXPECT_EQ(cache.find(makeKey(2)), nullptr) << "used longest ago";
    std::shared_ptr<const TileBlock> inUse = cache.find(makeKey(1));
    ASSERT_NE(inUse, nullptr);
    EXPECT_NE(cache.find(makeKey(3)), nullptr);
    EXPECT_EQ(models.getStats().mSize, 1u);

    budget.setBytes(getPackSize(1) + modelBytes);
    EXPECT_EQ(cache.find(makeKey(3)), nullptr);
    EXPECT_NE(cache.find(makeKey(1)), nullptr) << "in use, though used longer ago";
    EXPECT_EQ(models.getStats().mSize, 1u);

    inUse.reset();
    budget.setBytes(0);
    EXPECT_EQ(cache.getStats().mPacks.mSize, 0u);
    EXPECT_EQ(models.getStats().mSize, 0u);
    EXPECT_EQ(budget.getHeld(), 0u);
}
} // namespace
} // namespace Nav
