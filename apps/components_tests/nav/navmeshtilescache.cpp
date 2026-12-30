#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

#include <gtest/gtest.h>

#include <components/contentstore/key.hpp>
#include <components/nav/navigator/stats.hpp>
#include <components/nav/store/navmeshtilescache.hpp>
#include <components/nav/tile/tilemesh.hpp>
#include <components/nav/types/areatype.hpp>
#include <components/resource/cachebudget.hpp>

namespace {
using namespace testing;
using namespace Nav;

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

/// One entry nothing holds in a cache that goes by its use, as a model's does: stamped as it is made.
class ModelCache final : public Resource::BudgetedCache {
public:
    ModelCache(Resource::CacheBudget& budget, const std::uint64_t bytes)
        : mBudget(budget)
        , mBytes(bytes)
        , mUsed(budget.stamp()) {
        mBudget.join(*this, Resource::EvictionTurn::ByUse);
        mBudget.add(mBytes);
    }

    ~ModelCache() {
        mBudget.leave(*this);
        if (mKept) {
            mBudget.remove(mBytes);
        }
    }

    std::optional<std::uint64_t> oldestUnheld() override { return mKept ? std::optional(mUsed) : std::nullopt; }

    bool evictOldest(const std::uint64_t used) override {
        if (!mKept || used != mUsed) {
            return false;
        }
        mKept = false;
        mBudget.remove(mBytes);
        return true;
    }

    std::uint64_t destroyEvicted() override { return 0; }

    bool isKept() const { return mKept; }

private:
    Resource::CacheBudget& mBudget;
    std::uint64_t mBytes;
    std::uint64_t mUsed;
    bool mKept = true;
};

struct DetourNavigatorNavMeshTilesCacheTest : Test {
    const ContentStore::Key mKey{ { 1, 2 } };
    const ContentStore::Key mAnotherKey{ { 1, 3 } };
    const ContentStore::Key mThirdKey{ { 4, 2 } };
    const TileMesh mMesh = makeMesh(3, 1);

    /// A header of 24 bytes, 9 floats, 9 vertices' numbers and 4 bytes of a triangle, with 16, 24 and 1 a polygon.
    const std::size_t mItemSize = sizeof(NavMeshTilesCache::Item) + 24 + 9 * 4 + 9 * 2 + 4 + 3 * (16 + 24 + 1);
};

/// The tile `cache` holds under `key`, or nothing.
std::optional<TileMesh> get(NavMeshTilesCache& cache, const ContentStore::Key& key) {
    TileMesh mesh;
    return cache.get(key, mesh) ? std::optional(mesh) : std::nullopt;
}

TEST_F(DetourNavigatorNavMeshTilesCacheTest, an_empty_cache_leaves_the_mesh_it_is_handed) {
    Resource::CacheBudget budget(0);
    NavMeshTilesCache cache(budget);

    TileMesh mesh = mMesh;
    EXPECT_FALSE(cache.get(mKey, mesh));
    EXPECT_EQ(mesh, mMesh);
}

/// **A tile is its key and its mesh**, and nothing of what it was made from. What the cache held leaves the budget with
/// it.
TEST_F(DetourNavigatorNavMeshTilesCacheTest, a_tile_set_is_held_and_counted_until_the_cache_goes) {
    Resource::CacheBudget budget(mItemSize);
    {
        NavMeshTilesCache cache(budget);
        cache.set(mKey, mMesh);
        EXPECT_EQ(budget.getHeld(), mItemSize);
        EXPECT_EQ(get(cache, mKey), mMesh);

        const NavMeshTilesCacheStats stats = cache.getStats();
        EXPECT_EQ(stats.mBytes, mItemSize);
        EXPECT_EQ(stats.mTiles, 1u);
        EXPECT_EQ(stats.mGetCount, 1u);
        EXPECT_EQ(stats.mHitCount, 1u);
    }
    EXPECT_EQ(budget.getHeld(), 0u);
}

/// A second tile under a key the cache holds is dropped for the first.
TEST_F(DetourNavigatorNavMeshTilesCacheTest, a_key_goes_on_naming_the_tile_it_named_first) {
    Resource::CacheBudget budget(2 * mItemSize);
    NavMeshTilesCache cache(budget);

    cache.set(mKey, mMesh);
    cache.set(mKey, makeMesh(3, 2));
    EXPECT_EQ(get(cache, mKey), mMesh);
    EXPECT_EQ(budget.getHeld(), mItemSize);
    EXPECT_EQ(cache.getStats().mTiles, 1u);
}

/// Each word of the key tells two tiles apart.
TEST_F(DetourNavigatorNavMeshTilesCacheTest, another_key_finds_nothing) {
    Resource::CacheBudget budget(mItemSize);
    NavMeshTilesCache cache(budget);

    cache.set(mKey, mMesh);
    EXPECT_EQ(get(cache, mAnotherKey), std::nullopt) << "the second word differs";
    EXPECT_EQ(get(cache, mThirdKey), std::nullopt) << "the first word differs";

    const NavMeshTilesCacheStats stats = cache.getStats();
    EXPECT_EQ(stats.mGetCount, 2u);
    EXPECT_EQ(stats.mHitCount, 0u);
}

/// Room for two: a third lets the one set first go, or the one used longest ago where the first was used since.
TEST_F(DetourNavigatorNavMeshTilesCacheTest, the_tile_used_longest_ago_goes_first) {
    for (const bool firstUsedAgain : { false, true }) {
        SCOPED_TRACE(firstUsedAgain);
        Resource::CacheBudget budget(2 * mItemSize);
        NavMeshTilesCache cache(budget);

        cache.set(mKey, mMesh);
        cache.set(mAnotherKey, makeMesh(3, 2));
        if (firstUsedAgain) {
            ASSERT_EQ(get(cache, mKey), mMesh);
        }
        cache.set(mThirdKey, makeMesh(3, 3));

        EXPECT_EQ(get(cache, mKey).has_value(), firstUsedAgain);
        EXPECT_EQ(get(cache, mAnotherKey).has_value(), !firstUsedAgain);
        EXPECT_EQ(get(cache, mThirdKey), makeMesh(3, 3));
        EXPECT_EQ(budget.getHeld(), 2 * mItemSize);
    }
}

/// A tile past the whole budget is let go of with every other.
TEST_F(DetourNavigatorNavMeshTilesCacheTest, a_tile_past_the_budget_is_not_kept) {
    Resource::CacheBudget budget(2 * mItemSize);
    NavMeshTilesCache cache(budget);

    cache.set(mKey, mMesh);
    cache.set(mAnotherKey, makeMesh(20, 2));
    EXPECT_EQ(cache.getStats().mTiles, 0u);
    EXPECT_EQ(budget.getHeld(), 0u);
}

/// **A tile goes before another cache's entry, however much older that is**: a model older than every tile and one tile
/// fill the budget, and the next tile takes the first one's place. Once no tile is left to go, the model does.
TEST_F(DetourNavigatorNavMeshTilesCacheTest, a_tile_goes_before_an_older_entry_of_another_cache) {
    constexpr std::uint64_t modelBytes = 10;
    Resource::CacheBudget budget(mItemSize + modelBytes);
    const ModelCache model(budget, modelBytes);
    NavMeshTilesCache cache(budget);

    cache.set(mKey, mMesh);
    ASSERT_EQ(budget.getHeld(), mItemSize + modelBytes);

    cache.set(mAnotherKey, makeMesh(3, 2));
    EXPECT_EQ(get(cache, mKey), std::nullopt);
    EXPECT_TRUE(get(cache, mAnotherKey).has_value());
    EXPECT_TRUE(model.isKept()) << "older than the tile, and of a cache that goes by use";
    EXPECT_EQ(budget.getHeld(), mItemSize + modelBytes);

    budget.setBytes(0);
    EXPECT_FALSE(model.isKept()) << "no tile left to go";
    EXPECT_EQ(budget.getHeld(), 0u);
}
} // namespace
