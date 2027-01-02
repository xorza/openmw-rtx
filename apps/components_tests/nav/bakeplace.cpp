#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <stop_token>
#include <vector>

#include <gtest/gtest.h>

#include <BulletCollision/CollisionShapes/btBoxShape.h>
#include <BulletCollision/CollisionShapes/btCompoundShape.h>
#include <osg/Vec2i>
#include <osg/Vec3f>

#include <components/disk/filesystem.hpp>
#include <components/nav/navigator/bakeplace.hpp>
#include <components/nav/navigator/navigator.hpp>
#include <components/nav/navigator/settings.hpp>
#include <components/nav/navigator/stats.hpp>
#include <components/nav/scene/scene.hpp>
#include <components/nav/store/placeindex.hpp>
#include <components/nav/store/tilekey.hpp>
#include <components/nav/store/tilestore.hpp>
#include <components/nav/tile/agentvoxels.hpp>
#include <components/nav/tile/tilerange.hpp>
#include <components/nav/types/agentbounds.hpp>
#include <components/nav/types/heightfieldshape.hpp>
#include <components/nav/types/objectid.hpp>
#include <components/nav/types/objectplacement.hpp>
#include <components/resource/cachebudget.hpp>
#include <components/testing/util.hpp>
#include <components/threads/threadsystem.hpp>
#include <components/vitals/board.hpp>

#include "settings.hpp"

namespace Nav {
namespace {
/// A level cell of 8,192 units and a box on it.
struct NavBakePlaceTest : testing::Test {
    Settings mSettings = Tests::makeSettings();
    AgentBounds mPerson{ .mShapeType = CollisionShapeType::Aabb, .mHalfExtents = { 29, 29, 66 } };
    AgentBounds mGiant{ .mShapeType = CollisionShapeType::Aabb, .mHalfExtents = { 60, 60, 120 } };
    std::vector<AgentVoxels> mSizes{ toVoxels(mPerson, mSettings.mRecast).value(),
        toVoxels(mGiant, mSettings.mRecast).value() };
    std::shared_ptr<btBoxShape> mBox = std::make_shared<btBoxShape>(btVector3(100, 100, 40));
    Threads::ThreadSystem mThreads{ 2 };
    Disk::FileSystem mDisk;
    TileStore mStore{ mThreads, mDisk, TestingOpenMW::currentTestDirPath() / "navmesh" };

    void fill(SceneEdit edit, const bool hasBox) const {
        edit.addHeights(osg::Vec2i(0, 0), 8192, HeightfieldPlane{ 0 });
        if (hasBox) {
            const btTransform middle(btMatrix3x3::getIdentity(), btVector3(3300, 3300, 0));
            edit.add(ObjectId(mBox.get()), { .mGround = mBox }, middle, ObjectPlacement::Placed);
        }
    }

    std::optional<StoredPlace> bake(const bool hasBox, const std::stop_token& stop = {}) {
        Scene scene(mSettings.mRecast, std::chrono::nanoseconds::zero());
        fill(scene.edit(), hasBox);
        return bakeTiles(scene, scene.getRange(), stop);
    }

    std::optional<StoredPlace> bakeTiles(const Scene& scene, const TileRange& tiles, const std::stop_token& stop = {}) {
        const std::optional<std::vector<Ground>> grounds = gatherPlace(scene, tiles, mSettings.mRecast, stop);
        return grounds.has_value() ? bakePlace(*grounds, mSizes, mSettings.mRecast, mStore, stop) : std::nullopt;
    }
};

/// **A navigator over a baked store builds nothing**: each of its asks, at both sizes, is answered by the place, whose
/// first tile brings the others into the cache.
TEST_F(NavBakePlaceTest, playReadsWhatWasBaked) {
    const std::optional<StoredPlace> place = bake(true);
    ASSERT_TRUE(place.has_value());
    EXPECT_TRUE(std::ranges::is_sorted(place->mTiles));
    EXPECT_EQ(place->mKey, makePlaceKey(place->mTiles));
    mStore.flush();

    Resource::CacheBudget budget(Resource::CacheBudget::sUnbounded);
    Vitals::Board board{ std::span<std::byte>() };
    Navigator navigator(mThreads, board, mSettings, &mStore, budget, PlaceIndex(std::vector{ *place }));
    ASSERT_TRUE(navigator.setWalker(ObjectId(&mPerson), mPerson));
    ASSERT_TRUE(navigator.setWalker(ObjectId(&mGiant), mGiant));
    {
        SceneEdit edit = navigator.edit();
        fill(std::move(edit), true);
    }
    {
        SceneEdit edit = navigator.edit();
        navigator.update(edit, osg::Vec3f(3300, 3300, 0));
    }
    navigator.awaitAll();

    const TileCacheStats stats = navigator.getStats().mTiles;
    EXPECT_GT(stats.mAsked, place->mTiles.size());
    EXPECT_EQ(stats.mFound, stats.mAsked);
    EXPECT_EQ(stats.mBuilt, 0u);
    EXPECT_EQ(stats.mPacks.mSize, 1u);
    EXPECT_EQ(mStore.getStats().mFound, 1u) << "the place's file, once";
}

/// **Tiles of equal ground are one, with a tile of each size.** Four tiles of 64 units in a row of a flooded room: a
/// box in the first and a higher one in the last, whose shape reaches over the two between with nothing in them.
TEST_F(NavBakePlaceTest, tilesOfEqualGroundAreBakedOnce) {
    mSettings.mRecast.mRecastScaleFactor = 1;
    mSettings.mRecast.mCellSize = 1;
    btBoxShape box(btVector3(5, 5, 5));
    const auto room = std::make_shared<btCompoundShape>();
    room->addChildShape(btTransform(btMatrix3x3::getIdentity(), btVector3(32, 32, 0)), &box);
    room->addChildShape(btTransform(btMatrix3x3::getIdentity(), btVector3(3 * 64 + 32, 32, 7)), &box);
    Scene scene(mSettings.mRecast, std::chrono::nanoseconds::zero());
    {
        SceneEdit edit = scene.edit();
        edit.add(ObjectId(room.get()), { .mGround = room }, btTransform::getIdentity(), ObjectPlacement::Placed);
        edit.addWater(osg::Vec2i(0, 0), std::numeric_limits<std::int32_t>::max(), 100);
    }
    ASSERT_EQ(scene.getRange(), (TileRange{ .mBegin = { 0, 0 }, .mEnd = { 4, 1 } }));

    const std::optional<StoredPlace> place = bakeTiles(scene, scene.getRange());
    ASSERT_TRUE(place.has_value());
    EXPECT_EQ(place->mTiles.size(), std::size_t{ 3 * 2 });
}

/// **A place that stands is keyed and not built**, and one that was stopped is not stored, so the next start takes it
/// up.
TEST_F(NavBakePlaceTest, aStoredPlaceIsNotBuiltAgainAndAStoppedOneIsNotStored) {
    std::stop_source stop;
    stop.request_stop();
    EXPECT_FALSE(bake(true, stop.get_token()).has_value());
    mStore.flush();
    EXPECT_EQ(mStore.getStats().mWritten, 0u);

    const std::optional<StoredPlace> first = bake(true);
    mStore.flush();
    EXPECT_EQ(mStore.getStats().mWritten, 1u);
    const std::optional<StoredPlace> second = bake(true);
    mStore.flush();
    EXPECT_EQ(mStore.getStats().mWritten, 1u);
    ASSERT_TRUE(first.has_value());
    ASSERT_TRUE(second.has_value());
    EXPECT_EQ(second->mKey, first->mKey);
    EXPECT_EQ(second->mTiles, first->mTiles);

    const std::optional<StoredPlace> changed = bake(false);
    mStore.flush();
    ASSERT_TRUE(changed.has_value());
    EXPECT_NE(changed->mKey, first->mKey);
    EXPECT_EQ(mStore.getStats().mWritten, 2u);
}

/// Only the tiles asked for are of the place, and one with nothing in it stores nothing.
TEST_F(NavBakePlaceTest, aPlaceHoldsTheTilesAskedForAlone) {
    Scene scene(mSettings.mRecast, std::chrono::nanoseconds::zero());
    fill(scene.edit(), true);
    const auto countTiles = [&](const TileRange& tiles) {
        const std::optional<StoredPlace> place = bakeTiles(scene, tiles);
        return place.has_value() ? place->mTiles.size() : std::size_t{ 0 };
    };
    // Tile 4 has the box, and 3 is bare ground.
    EXPECT_EQ(countTiles({ .mBegin = { 4, 4 }, .mEnd = { 5, 5 } }), 2u);
    EXPECT_EQ(countTiles({ .mBegin = { 3, 4 }, .mEnd = { 5, 5 } }), 4u);
    mStore.flush();
    EXPECT_EQ(mStore.getStats().mWritten, 2u);

    EXPECT_EQ(countTiles({ .mBegin = { 100, 100 }, .mEnd = { 105, 105 } }), 0u);
    EXPECT_EQ(countTiles({ .mBegin = { 4, 4 }, .mEnd = { 4, 4 } }), 0u);
    mStore.flush();
    EXPECT_EQ(mStore.getStats().mWritten, 2u);
}
} // namespace
} // namespace Nav
