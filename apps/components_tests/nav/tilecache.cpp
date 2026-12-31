#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <utility>
#include <vector>

#include <gtest/gtest.h>

#include <components/contentstore/key.hpp>
#include <components/contentstore/store.hpp>
#include <components/nav/store/tilecache.hpp>
#include <components/nav/store/tilepack.hpp>
#include <components/nav/store/tilestore.hpp>
#include <components/nav/tile/tilemesh.hpp>
#include <components/nav/types/areatype.hpp>
#include <components/resource/budgetedobjectcache.hpp>
#include <components/resource/cachebudget.hpp>
#include <components/testing/util.hpp>

namespace Nav {
namespace {
/// A tile of `polygons` triangles, each at the height `height`: two heights make two tiles of one size.
TileMesh makeMesh(const std::size_t polygons, const float height) {
    std::vector<std::uint32_t> detailMeshes;
    std::vector<std::uint16_t> corners;
    for (std::size_t i = 0; i < polygons; ++i) {
        detailMeshes.insert(detailMeshes.end(), { 0, 3, 0, 1 });
        corners.insert(corners.end(), { 0, 1, 2 });
        corners.insert(corners.end(), 2 * TileMesh::sPolygonVertices - 3, TileMesh::sNoVertex);
    }
    const std::vector<float> detailVertices{ 0, height, 0, 1, height, 0, 0, height, 1 };
    const std::vector<std::uint16_t> vertices{ 0, 0, 0, 5, 0, 0, 0, 0, 5 };
    const std::vector<std::uint8_t> areas(polygons, AreaType_ground);
    const std::vector<std::uint8_t> detailTriangles{ 0, 1, 2, 0 };
    return TileMesh(
        TileMeshView{ .mMinHeight = height,
            .mMaxHeight = height,
            .mDetailMeshes = detailMeshes,
            .mDetailVertices = detailVertices,
            .mVertices = vertices,
            .mPolygons = corners,
            .mAreas = areas,
            .mDetailTriangles = detailTriangles }
    );
}

ContentStore::Key makeKey(const std::uint64_t first, const std::uint64_t second = 0) {
    return ContentStore::Key{ .mHash = { first, second } };
}

/// What a pack of `tiles` tiles of `makeMesh(3)` holds. A mesh is a header of 24 bytes, 9 floats, 9 vertices' numbers
/// and 4 bytes of a triangle, with 16, 24 and 1 a polygon.
constexpr std::uint64_t getPackSize(const std::uint64_t tiles) {
    return sizeof(TilePack) + tiles * (sizeof(StoredTile) + 24 + 9 * 4 + 9 * 2 + 4 + 3 * (16 + 24 + 1));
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
        writeIndex(store);
    }

    void writeIndex(TileStore& store) const {
        const std::vector<StoredPlace> places{ { .mKey = mPlace, .mTiles = { makeKey(3), makeKey(5) } } };
        store.writeIndex(makeKey(1000), places);
        store.flush();
    }
};

/// Each word of a key tells two tiles apart, whatever order they came in.
TEST(NavTilePackTest, aTileIsFoundByItsWholeKey) {
    std::vector<StoredTile> tiles;
    tiles.push_back({ .mKey = makeKey(2, 1), .mMesh = makeMesh(3, 1) });
    tiles.push_back({ .mKey = makeKey(1, 2), .mMesh = makeMesh(3, 2) });
    tiles.push_back({ .mKey = makeKey(1, 1), .mMesh = TileMesh() });
    const TilePack pack(std::move(tiles));
    ASSERT_NE(pack.find(makeKey(2, 1)), nullptr);
    EXPECT_EQ(*pack.find(makeKey(2, 1)), makeMesh(3, 1));
    ASSERT_NE(pack.find(makeKey(1, 2)), nullptr);
    EXPECT_EQ(*pack.find(makeKey(1, 2)), makeMesh(3, 2));
    ASSERT_NE(pack.find(makeKey(1, 1)), nullptr);
    EXPECT_TRUE(pack.find(makeKey(1, 1))->isEmpty());
    EXPECT_EQ(pack.find(makeKey(2, 2)), nullptr);
    EXPECT_EQ(TilePack().find(makeKey(1, 1)), nullptr);
}

/// **A second tile of a place reads no file**, and what the cache held leaves the budget with it.
TEST_F(NavTileCacheTest, aPlaceIsReadOnceForAllItsTiles) {
    TileStore store(mFolder);
    writePlace(store);
    {
        TileCache cache(&store, mBudget);
        const std::shared_ptr<const TileMesh> first = cache.find(makeKey(5));
        const std::shared_ptr<const TileMesh> second = cache.find(makeKey(3));
        ASSERT_NE(first, nullptr);
        ASSERT_NE(second, nullptr);
        EXPECT_EQ(*first, mMesh);
        EXPECT_EQ(*second, mOther);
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
    for (const bool isGone : { true, false }) {
        SCOPED_TRACE(isGone);
        const std::filesystem::path folder = mFolder / (isGone ? "gone" : "lacking");
        {
            TileStore store(folder);
            if (!isGone) {
                store.writePlace(mPlace, std::vector<StoredTile>{ { .mKey = makeKey(4), .mMesh = mOther } });
            }
            writeIndex(store);
            TileCache cache(&store, mBudget);
            EXPECT_EQ(cache.find(makeKey(3)), nullptr);
            const ContentStore::Stats before = store.getStats();
            EXPECT_EQ(cache.find(makeKey(5)), nullptr);
            // The tile's own file is looked for, and the place's not again.
            const ContentStore::Stats asked = store.getStats().since(before);
            EXPECT_EQ(asked.mFound, 0u);
            EXPECT_EQ(asked.mMissed, 1u);

            cache.keep(makeKey(3), mMesh);
            const std::shared_ptr<const TileMesh> kept = cache.find(makeKey(3));
            ASSERT_NE(kept, nullptr);
            EXPECT_EQ(*kept, mMesh);
            EXPECT_EQ(cache.getStats().mBuilt, 1u);
            store.flush();
        }

        TileStore store(folder);
        ASSERT_TRUE(store.readIndex(makeKey(1000)));
        const ContentStore::Stats before = store.getStats();
        TileCache cache(&store, mBudget);
        for (std::size_t asked = 0; asked < 2; ++asked) {
            const std::shared_ptr<const TileMesh> read = cache.find(makeKey(3));
            ASSERT_NE(read, nullptr);
            EXPECT_EQ(*read, mMesh);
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
    const std::shared_ptr<const TileMesh> kept = cache.find(makeKey(3));
    ASSERT_NE(kept, nullptr);
    EXPECT_EQ(*kept, mMesh);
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
    std::shared_ptr<const TileMesh> inUse = cache.find(makeKey(1));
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
