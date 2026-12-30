#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <future>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <tuple>
#include <utility>
#include <vector>

#include <gtest/gtest.h>

#include <BulletCollision/CollisionShapes/btBoxShape.h>
#include <DetourAlloc.h>
#include <DetourNavMesh.h>

#include <components/contentstore/key.hpp>
#include <components/files/conversion.hpp>
#include <components/loadinglistener/loadinglistener.hpp>
#include <components/nav/debugdraw/debug.hpp>
#include <components/nav/navigator/asyncnavmeshupdater.hpp>
#include <components/nav/navigator/clock.hpp>
#include <components/nav/scene/gathergeometry.hpp>
#include <components/nav/store/navmeshtilestore.hpp>
#include <components/nav/store/tilekey.hpp>
#include <components/nav/tile/agentvoxels.hpp>
#include <components/nav/tile/tilebytes.hpp>
#include <components/nav/tile/tilegeometry.hpp>
#include <components/nav/tile/tilemesh.hpp>
#include <components/resource/cachebudget.hpp>
#include <components/testing/util.hpp>

#include "rest.hpp"
#include "settings.hpp"
#include "voxelscene.hpp"

namespace {
using namespace testing;
using namespace Nav;
using namespace Nav::Tests;

void addHeightFieldPlane(
    TileCachedRecastMeshManager& recastMeshManager,
    const osg::Vec2i cellPosition = osg::Vec2i(0, 0)
) {
    const std::int32_t cellSize = 8192;
    recastMeshManager.addHeightfield(cellPosition, cellSize, HeightfieldPlane{ 0 }, nullptr);
}

void addObject(
    const btBoxShape& shape,
    TileCachedRecastMeshManager& recastMeshManager,
    const std::string& fileHash = "test_hash"
) {
    const ObjectId id(&shape);
    auto bulletShape = std::make_shared<Resource::BulletShape>();
    constexpr VFS::Path::NormalizedView test("test.nif");
    bulletShape->mFileName = test;
    bulletShape->mFileHash = fileHash;
    const CollisionShape collisionShape(std::make_shared<Resource::BulletShapeInstance>(bulletShape), shape);
    recastMeshManager.addObject(
        id, collisionShape, btTransform::getIdentity(), AreaType_ground, ObjectPlacement::Placed, nullptr
    );
}

/// A clock a test moves itself, read by the updater's workers as well as by the test.
class ManualClock final : public Clock {
public:
    std::chrono::steady_clock::time_point now() const override { return mNow.load(); }

    void advance(std::chrono::steady_clock::duration by) { mNow.store(mNow.load() + by); }

private:
    /// Past the epoch, which a job's process time holds where it is not delayed.
    std::atomic<std::chrono::steady_clock::time_point> mNow{
        std::chrono::steady_clock::time_point(std::chrono::hours(1))
    };
};

/// Lets the workers at the recast meshes once a wait has begun: a wait that stood drops the guard, and one
/// that passed leaves it held.
struct UnlockOnLoad : Loading::Listener {
    ScopedUpdateGuard mGuard;

    void loadingOn() override { mGuard.reset(); }
};

/// Stops the thread that makes a tile's data at the allocation Detour makes it in, until it is let go. A static,
/// as Detour's allocator is a function without user data.
class TileMakingStopped {
public:
    TileMakingStopped() {
        sStopped = this;
        dtAllocSetCustom(&allocate, &std::free);
    }

    ~TileMakingStopped() {
        dtAllocSetCustom(nullptr, nullptr);
        sStopped = nullptr;
    }

    TileMakingStopped(const TileMakingStopped&) = delete;
    TileMakingStopped& operator=(const TileMakingStopped&) = delete;

    void awaitReached() { mReached.get_future().wait(); }

    void letGo() { mLetGo.set_value(); }

private:
    static void* allocate(std::size_t size, dtAllocHint hint) {
        if (hint == DT_ALLOC_PERM && !sStopped->mTaken.exchange(true)) {
            sStopped->mReached.set_value();
            sStopped->mLetGo.get_future().wait();
        }
        return std::malloc(size);
    }

    static inline TileMakingStopped* sStopped = nullptr;

    std::atomic<bool> mTaken = false;
    std::promise<void> mReached;
    std::promise<void> mLetGo;
};

struct DetourNavigatorAsyncNavMeshUpdaterTest : Test {
    Settings mSettings = makeSettings();
    TileCachedRecastMeshManager mRecastMeshManager{ mSettings.mRecast };
    OffMeshConnectionsManager mOffMeshConnectionsManager{ mSettings.mRecast };
    const AgentBounds mAgentBounds{ .mShapeType = CollisionShapeType::Aabb, .mHalfExtents = { 29, 29, 66 } };
    const TilePosition mPlayerTile{ 0, 0 };
    const ESM::RefId mWorldspace = ESM::RefId::stringRefId("sys::default");
    const btBoxShape mBox{ btVector3(100, 100, 20) };
    Loading::Listener mListener;
    Resource::CacheBudget mBudget{ Resource::CacheBudget::sUnbounded };

    ContentStore::Key keyOf(const RecastMesh& recastMesh, const TilePosition& tile) const {
        const TileGeometry geometry = gatherGeometry(recastMesh, tile, mSettings.mRecast);
        return makeTileKey(
            digestGeometry(geometry, mSettings.mRecast), toVoxels(mAgentBounds, mSettings.mRecast).value()
        );
    }
};

TEST_F(DetourNavigatorAsyncNavMeshUpdaterTest, for_all_jobs_done_when_empty_wait_should_terminate) {
    AsyncNavMeshUpdater updater{ mSettings, mRecastMeshManager, mOffMeshConnectionsManager, nullptr, mBudget };
    updater.wait(WaitConditionType::allJobsDone, &mListener);
}

TEST_F(DetourNavigatorAsyncNavMeshUpdaterTest, for_required_tiles_present_when_empty_wait_should_terminate) {
    AsyncNavMeshUpdater updater(mSettings, mRecastMeshManager, mOffMeshConnectionsManager, nullptr, mBudget);
    updater.wait(WaitConditionType::requiredTilesPresent, &mListener);
}

TEST_F(DetourNavigatorAsyncNavMeshUpdaterTest, post_should_generate_navmesh_tile) {
    mRecastMeshManager.setWorldspace(mWorldspace, nullptr);
    addHeightFieldPlane(mRecastMeshManager);
    AsyncNavMeshUpdater updater(mSettings, mRecastMeshManager, mOffMeshConnectionsManager, nullptr, mBudget);
    const auto navMeshCacheItem = std::make_shared<GuardedNavMeshCacheItem>(std::size_t{ 1 }, mSettings);
    const std::map<TilePosition, ChangeType> changedTiles{ { TilePosition{ 0, 0 }, ChangeType::add } };
    updater.post(mAgentBounds, navMeshCacheItem, mPlayerTile, mWorldspace, changedTiles);
    updater.wait(WaitConditionType::allJobsDone, &mListener);
    EXPECT_NE(navMeshCacheItem->lockConst()->getImpl().getTileRefAt(0, 0, 0), 0u);
    EXPECT_EQ(updater.getStats().mPosted, 1);
}

/// **A path query does not wait while a tile is made**: the mesh is free to lock with a worker stopped inside
/// Detour's making of the tile's data, on the way of a tile just built and of one the store was asked for.
TEST_F(DetourNavigatorAsyncNavMeshUpdaterTest, mesh_should_not_be_locked_while_a_tile_is_made) {
    mRecastMeshManager.setWorldspace(mWorldspace, nullptr);
    addHeightFieldPlane(mRecastMeshManager);
    for (const bool stored : { false, true }) {
        SCOPED_TRACE(stored);
        AsyncNavMeshUpdater updater(
            mSettings, mRecastMeshManager, mOffMeshConnectionsManager,
            stored ? std::make_unique<NavMeshTileStore>(TestingOpenMW::currentTestDirPath() / "navmesh") : nullptr,
            mBudget
        );
        const auto navMeshCacheItem = std::make_shared<GuardedNavMeshCacheItem>(std::size_t{ 1 }, mSettings);

        TileMakingStopped making;
        updater.post(mAgentBounds, navMeshCacheItem, mPlayerTile, mWorldspace, { { mPlayerTile, ChangeType::add } });
        making.awaitReached();
        std::future<void> locked = std::async(std::launch::async, [&] { std::ignore = navMeshCacheItem->lock(); });
        EXPECT_EQ(locked.wait_for(std::chrono::seconds(1)), std::future_status::ready);
        making.letGo();
        locked.wait();
        updater.wait(WaitConditionType::allJobsDone, &mListener);
        EXPECT_NE(navMeshCacheItem->lockConst()->getImpl().getTileRefAt(0, 0, 0), 0u);
    }
}

/// **A tile the mesh has no room for is told as failed**, and the one it was to replace as lost: Detour refuses a
/// tile of more polygons than the mesh's limit has bits for.
TEST_F(DetourNavigatorAsyncNavMeshUpdaterTest, tile_of_too_many_polygons_should_fail) {
    mRecastMeshManager.setWorldspace(mWorldspace, nullptr);
    addHeightFieldPlane(mRecastMeshManager);
    addObject(mBox, mRecastMeshManager);
    AsyncNavMeshUpdater updater(mSettings, mRecastMeshManager, mOffMeshConnectionsManager, nullptr, mBudget);
    const auto built = std::make_shared<GuardedNavMeshCacheItem>(std::size_t{ 1 }, mSettings);
    updater.post(mAgentBounds, built, mPlayerTile, mWorldspace, { { mPlayerTile, ChangeType::add } });
    updater.wait(WaitConditionType::allJobsDone, &mListener);

    const auto locked = built->lockConst();
    const dtMeshTile* const tile = getTile(locked->getImpl(), mPlayerTile);
    ASSERT_NE(tile, nullptr);
    ASSERT_GT(tile->header->polyCount, 1);
    const auto copyTile = [&] {
        auto* const data = static_cast<std::uint8_t*>(dtAlloc(static_cast<std::size_t>(tile->dataSize), DT_ALLOC_PERM));
        std::memcpy(data, tile->data, static_cast<std::size_t>(tile->dataSize));
        return TileBytes{ .mData{ data }, .mSize = tile->dataSize };
    };

    NavMeshCacheItem roomy(1, mSettings);
    EXPECT_EQ(roomy.updateTile(mPlayerTile, {}, copyTile()), UpdateNavMeshStatus::added);

    mSettings.mRecast.mMaxPolygons = 1;
    NavMeshCacheItem small(1, mSettings);
    EXPECT_EQ(small.updateTile(mPlayerTile, {}, copyTile()), UpdateNavMeshStatus::failed);
    small.markAsEmpty(mPlayerTile);
    EXPECT_EQ(small.updateTile(mPlayerTile, {}, copyTile()), UpdateNavMeshStatus::lost);
    EXPECT_FALSE(small.isEmptyTile(mPlayerTile));
}

TEST_F(DetourNavigatorAsyncNavMeshUpdaterTest, wait_requires_rebuilt_tile) {
    mSettings.mMinUpdateInterval = std::chrono::milliseconds(0);
    mRecastMeshManager.setWorldspace(mWorldspace, nullptr);
    addHeightFieldPlane(mRecastMeshManager);
    AsyncNavMeshUpdater updater(mSettings, mRecastMeshManager, mOffMeshConnectionsManager, nullptr, mBudget);
    const auto navMeshCacheItem = std::make_shared<GuardedNavMeshCacheItem>(std::size_t{ 1 }, mSettings);

    updater.post(mAgentBounds, navMeshCacheItem, mPlayerTile, mWorldspace, { { mPlayerTile, ChangeType::add } });
    updater.wait(WaitConditionType::allJobsDone, &mListener);
    ASSERT_NE(navMeshCacheItem->lockConst()->getImpl().getTileRefAt(0, 0, 0), 0u);

    mRecastMeshManager.removeHeightfield(osg::Vec2i(0, 0), nullptr);
    mRecastMeshManager.takeChangedTiles(nullptr);
    updater.post(mAgentBounds, navMeshCacheItem, mPlayerTile, mWorldspace, { { mPlayerTile, ChangeType::remove } });
    updater.wait(WaitConditionType::allJobsDone, &mListener);
    ASSERT_EQ(navMeshCacheItem->lockConst()->getImpl().getTileRefAt(0, 0, 0), 0u);

    addHeightFieldPlane(mRecastMeshManager);
    UnlockOnLoad listener;
    listener.mGuard = mRecastMeshManager.makeUpdateGuard();
    updater.post(mAgentBounds, navMeshCacheItem, mPlayerTile, mWorldspace, { { mPlayerTile, ChangeType::update } });
    updater.wait(WaitConditionType::requiredTilesPresent, &listener);
    EXPECT_FALSE(listener.mGuard);
    EXPECT_NE(navMeshCacheItem->lockConst()->getImpl().getTileRefAt(0, 0, 0), 0u);

    listener.mGuard.reset();
    updater.wait(WaitConditionType::allJobsDone, &mListener);
}

/// **A wait stands on a tile its mesh lacks, however the mesh came to lack it**: a tile the mesh held and
/// dropped as too far from the player, posted again once the player is back; and the same tile of the mesh an
/// agent is given in place of one that held it, as at a change of worldspace. The mesh is asked: a record
/// kept beside it held both as present, and the wait passed them.
TEST_F(
    DetourNavigatorAsyncNavMeshUpdaterTest,
    wait_should_stand_on_a_tile_dropped_as_too_far_and_on_one_of_a_new_mesh
) {
    mRecastMeshManager.setWorldspace(mWorldspace, nullptr);
    addHeightFieldPlane(mRecastMeshManager);
    AsyncNavMeshUpdater updater(mSettings, mRecastMeshManager, mOffMeshConnectionsManager, nullptr, mBudget);
    const auto holdsTile = [&](const SharedNavMeshCacheItem& navMesh) {
        return navMesh->lockConst()->getImpl().getTileRefAt(mPlayerTile.x(), mPlayerTile.y(), 0) != 0;
    };
    const auto waitStandsOn = [&](const SharedNavMeshCacheItem& navMesh) {
        UnlockOnLoad listener;
        listener.mGuard = mRecastMeshManager.makeUpdateGuard();
        updater.post(mAgentBounds, navMesh, mPlayerTile, mWorldspace, { { mPlayerTile, ChangeType::add } });
        updater.wait(WaitConditionType::requiredTilesPresent, &listener);
        EXPECT_FALSE(listener.mGuard);
        EXPECT_TRUE(holdsTile(navMesh));
        listener.mGuard.reset();
        updater.wait(WaitConditionType::allJobsDone, &mListener);
    };

    const auto first = std::make_shared<GuardedNavMeshCacheItem>(std::size_t{ 1 }, mSettings);
    updater.post(mAgentBounds, first, mPlayerTile, mWorldspace, { { mPlayerTile, ChangeType::add } });
    updater.wait(WaitConditionType::allJobsDone, &mListener);
    ASSERT_TRUE(holdsTile(first));
    {
        SCOPED_TRACE("a new mesh");
        const auto second = std::make_shared<GuardedNavMeshCacheItem>(std::size_t{ 2 }, mSettings);
        waitStandsOn(second);
    }
    {
        SCOPED_TRACE("dropped as too far");
        updater.post(mAgentBounds, first, TilePosition(100, 100), mWorldspace, { { mPlayerTile, ChangeType::remove } });
        updater.wait(WaitConditionType::allJobsDone, &mListener);
        ASSERT_FALSE(holdsTile(first));
        waitStandsOn(first);
    }
}

/// **A job is of a mesh's tile, and one of another mesh for the same agent and tile is another job**: a tile
/// of the first mesh is posted again within the update interval on a clock that stands, so its job is queued
/// for good, and the agent is given a second mesh, as at a change of worldspace. The post for the second mesh
/// is the third job posted and is put off by nothing, the first mesh's last update being no update of its
/// own, and its tile comes in. Told by agent and tile, it was dropped as the queued job posted twice.
TEST_F(
    DetourNavigatorAsyncNavMeshUpdaterTest,
    post_for_a_new_mesh_should_not_be_dropped_behind_a_job_of_the_mesh_before
) {
    mSettings.mMinUpdateInterval = std::chrono::milliseconds(250);
    mRecastMeshManager.setWorldspace(mWorldspace, nullptr);
    addHeightFieldPlane(mRecastMeshManager);
    const ManualClock clock;
    AsyncNavMeshUpdater updater(mSettings, mRecastMeshManager, mOffMeshConnectionsManager, nullptr, mBudget, clock);
    const std::map<TilePosition, ChangeType> changedTiles{ { mPlayerTile, ChangeType::update } };

    const auto first = std::make_shared<GuardedNavMeshCacheItem>(std::size_t{ 1 }, mSettings);
    updater.post(mAgentBounds, first, mPlayerTile, mWorldspace, changedTiles);
    updater.wait(WaitConditionType::allJobsDone, &mListener);
    ASSERT_NE(first->lockConst()->getImpl().getTileRefAt(0, 0, 0), 0u);
    updater.post(mAgentBounds, first, mPlayerTile, mWorldspace, changedTiles);
    ASSERT_EQ(updater.getStats().mWaiting.mDelayed, 1);

    const auto second = std::make_shared<GuardedNavMeshCacheItem>(std::size_t{ 2 }, mSettings);
    updater.post(mAgentBounds, second, mPlayerTile, mWorldspace, changedTiles);
    EXPECT_EQ(updater.getStats().mPosted, 3);
    EXPECT_EQ(updater.getStats().mWaiting.mDelayed, 1);
    updater.wait(WaitConditionType::requiredTilesPresent, nullptr);
    EXPECT_NE(second->lockConst()->getImpl().getTileRefAt(0, 0, 0), 0u);
    const AsyncNavMeshUpdaterStats stats = updater.getStats();
    EXPECT_EQ(stats.mJobs, 1);
    EXPECT_EQ(stats.mWaiting.mDelayed, 1);
}

/// **A wait for the required tiles ends with their jobs**, woken by the last of them, **and takes what it
/// stands on out of its delay**. Three tiles are posted again within the update interval on a clock that
/// stands, so none comes due: (-2, 0), which lies off the heightfield, so the mesh lacks it, 2 from the player;
/// (-5, 0), lacked as well and as far as the wait's reach ends; and (1, 0), which the mesh holds. The wait
/// stands on the first alone and runs it, and the other two are still to come when it ends. Unwoken, or with
/// the first left to its delay, the wait would not end.
TEST_F(DetourNavigatorAsyncNavMeshUpdaterTest, wait_for_required_tiles_should_end_with_their_jobs) {
    mSettings.mWaitUntilMinDistanceToPlayer = 5;
    mSettings.mMinUpdateInterval = std::chrono::milliseconds(250);
    mRecastMeshManager.setWorldspace(mWorldspace, nullptr);
    addHeightFieldPlane(mRecastMeshManager);
    const ManualClock clock;
    AsyncNavMeshUpdater updater(mSettings, mRecastMeshManager, mOffMeshConnectionsManager, nullptr, mBudget, clock);
    const auto navMeshCacheItem = std::make_shared<GuardedNavMeshCacheItem>(std::size_t{ 1 }, mSettings);

    const std::map<TilePosition, ChangeType> delayed{
        { TilePosition{ -2, 0 }, ChangeType::update },
        { TilePosition{ -5, 0 }, ChangeType::update },
        { TilePosition{ 1, 0 }, ChangeType::update },
    };
    updater.post(mAgentBounds, navMeshCacheItem, mPlayerTile, mWorldspace, delayed);
    updater.wait(WaitConditionType::allJobsDone, &mListener);
    {
        const auto navMesh = navMeshCacheItem->lockConst();
        ASSERT_EQ(navMesh->getImpl().getTileRefAt(-2, 0, 0), 0u);
        ASSERT_EQ(navMesh->getImpl().getTileRefAt(-5, 0, 0), 0u);
        ASSERT_NE(navMesh->getImpl().getTileRefAt(1, 0, 0), 0u);
    }
    updater.post(mAgentBounds, navMeshCacheItem, mPlayerTile, mWorldspace, delayed);
    ASSERT_EQ(updater.getStats().mWaiting.mDelayed, 3);

    updater.post(mAgentBounds, navMeshCacheItem, mPlayerTile, mWorldspace, { { mPlayerTile, ChangeType::add } });
    updater.wait(WaitConditionType::requiredTilesPresent, nullptr);
    EXPECT_NE(navMeshCacheItem->lockConst()->getImpl().getTileRefAt(0, 0, 0), 0u);
    const AsyncNavMeshUpdaterStats stats = updater.getStats();
    EXPECT_EQ(stats.mJobs, 2);
    EXPECT_EQ(stats.mWaiting.mDelayed, 2);
}

/// **A job posted while its tile's job is at work runs when that one ends**: the first job held at work by the
/// recast meshes' guard, the tile is posted again with a worker free to take it. On a clock that stands the
/// job is put off by no interval, and runs as the first ends. **The tile at work is its mesh's**: the same
/// tile posted for another mesh of the agent is taken beside the first and held for nothing.
TEST_F(DetourNavigatorAsyncNavMeshUpdaterTest, job_of_a_locked_tile_should_run_when_the_tile_is_unlocked) {
    mSettings.mAsyncNavMeshUpdaterThreads = 3;
    mSettings.mMinUpdateInterval = std::chrono::milliseconds(250);
    mRecastMeshManager.setWorldspace(mWorldspace, nullptr);
    addHeightFieldPlane(mRecastMeshManager);
    const ManualClock clock;
    AsyncNavMeshUpdater updater(mSettings, mRecastMeshManager, mOffMeshConnectionsManager, nullptr, mBudget, clock);
    const auto navMeshCacheItem = std::make_shared<GuardedNavMeshCacheItem>(std::size_t{ 1 }, mSettings);

    ScopedUpdateGuard guard = mRecastMeshManager.makeUpdateGuard();
    updater.post(mAgentBounds, navMeshCacheItem, mPlayerTile, mWorldspace, { { mPlayerTile, ChangeType::add } });
    while (updater.getStats().mProcessing != 1) {
        std::this_thread::yield();
    }
    const auto otherMesh = std::make_shared<GuardedNavMeshCacheItem>(std::size_t{ 2 }, mSettings);
    updater.post(mAgentBounds, otherMesh, mPlayerTile, mWorldspace, { { mPlayerTile, ChangeType::add } });
    while (updater.getStats().mProcessing != 2) {
        std::this_thread::yield();
    }
    updater.post(mAgentBounds, navMeshCacheItem, mPlayerTile, mWorldspace, { { mPlayerTile, ChangeType::update } });
    while (updater.getStats().mWaiting.mUpdating != 0) {
        std::this_thread::yield();
    }
    {
        const AsyncNavMeshUpdaterStats stats = updater.getStats();
        ASSERT_EQ(stats.mWaiting.mDelayed, 0) << "put off by the update interval";
        EXPECT_EQ(stats.mJobs, 3);
        EXPECT_EQ(stats.mProcessing, 2);
    }

    guard.reset();
    updater.wait(WaitConditionType::allJobsDone, &mListener);
    const AsyncNavMeshUpdaterStats stats = updater.getStats();
    EXPECT_EQ(stats.mJobs, 0);
    EXPECT_EQ(stats.mPosted, 3);
    EXPECT_NE(navMeshCacheItem->lockConst()->getImpl().getTileRefAt(0, 0, 0), 0u);
    EXPECT_NE(otherMesh->lockConst()->getImpl().getTileRefAt(0, 0, 0), 0u);
}

TEST_F(DetourNavigatorAsyncNavMeshUpdaterTest, shouldSetProgressRangeToAbsentTilesCloserThanWaitDistance) {
    struct RecordProgressRange : UnlockOnLoad {
        std::size_t mProgressRange = 0;

        void setProgressRange(std::size_t range) override { mProgressRange = range; }
    };

    mSettings.mWaitUntilMinDistanceToPlayer = 2;
    AsyncNavMeshUpdater updater(mSettings, mRecastMeshManager, mOffMeshConnectionsManager, nullptr, mBudget);
    const auto navMeshCacheItem = std::make_shared<GuardedNavMeshCacheItem>(std::size_t{ 1 }, mSettings);
    const std::map<TilePosition, ChangeType> changedTiles{
        { TilePosition(0, 0), ChangeType::add },
        { TilePosition(1, 0), ChangeType::add },
        { TilePosition(0, 1), ChangeType::add },
        { TilePosition(2, 0), ChangeType::add },
        { TilePosition(1, 1), ChangeType::add },
    };
    RecordProgressRange listener;
    listener.mGuard = mRecastMeshManager.makeUpdateGuard();
    updater.post(mAgentBounds, navMeshCacheItem, mPlayerTile, mWorldspace, changedTiles);
    updater.wait(WaitConditionType::requiredTilesPresent, &listener);
    EXPECT_EQ(listener.mProgressRange, 3);
}

TEST_F(DetourNavigatorAsyncNavMeshUpdaterTest, repeated_post_should_lead_to_cache_hit) {
    mRecastMeshManager.setWorldspace(mWorldspace, nullptr);
    addHeightFieldPlane(mRecastMeshManager);
    AsyncNavMeshUpdater updater(mSettings, mRecastMeshManager, mOffMeshConnectionsManager, nullptr, mBudget);
    const auto navMeshCacheItem = std::make_shared<GuardedNavMeshCacheItem>(std::size_t{ 1 }, mSettings);
    const std::map<TilePosition, ChangeType> changedTiles{ { TilePosition{ 0, 0 }, ChangeType::add } };
    updater.post(mAgentBounds, navMeshCacheItem, mPlayerTile, mWorldspace, changedTiles);
    updater.wait(WaitConditionType::allJobsDone, &mListener);
    {
        const auto stats = updater.getStats();
        ASSERT_EQ(stats.mCache.mGetCount, 1);
        ASSERT_EQ(stats.mCache.mHitCount, 0);
    }
    updater.post(mAgentBounds, navMeshCacheItem, mPlayerTile, mWorldspace, changedTiles);
    updater.wait(WaitConditionType::allJobsDone, &mListener);
    {
        const auto stats = updater.getStats();
        EXPECT_EQ(stats.mCache.mGetCount, 2);
        EXPECT_EQ(stats.mCache.mHitCount, 1);
    }
}

/// **A tile that changed after it was first made is kept as one first made is**: a cell arriving beside a tile
/// changes it, and the tile it then is has a key as any other.
TEST_F(DetourNavigatorAsyncNavMeshUpdaterTest, post_for_update_change_type_should_lead_to_cache_hit) {
    mRecastMeshManager.setWorldspace(mWorldspace, nullptr);
    addHeightFieldPlane(mRecastMeshManager);
    AsyncNavMeshUpdater updater(mSettings, mRecastMeshManager, mOffMeshConnectionsManager, nullptr, mBudget);
    const auto navMeshCacheItem = std::make_shared<GuardedNavMeshCacheItem>(std::size_t{ 1 }, mSettings);
    const std::map<TilePosition, ChangeType> changedTiles{ { TilePosition{ 0, 0 }, ChangeType::update } };
    updater.post(mAgentBounds, navMeshCacheItem, mPlayerTile, mWorldspace, changedTiles);
    updater.wait(WaitConditionType::allJobsDone, &mListener);
    {
        const auto stats = updater.getStats();
        ASSERT_EQ(stats.mCache.mGetCount, 1);
        ASSERT_EQ(stats.mCache.mHitCount, 0);
    }
    updater.post(mAgentBounds, navMeshCacheItem, mPlayerTile, mWorldspace, changedTiles);
    updater.wait(WaitConditionType::allJobsDone, &mListener);
    {
        const auto stats = updater.getStats();
        EXPECT_EQ(stats.mCache.mGetCount, 2);
        EXPECT_EQ(stats.mCache.mHitCount, 1);
    }
}

/// **A generated tile is written to the store under the key of its mesh**, read back as the store's, a tile
/// of a model with no file hash too: the key is the triangles, whatever file made them.
TEST_F(DetourNavigatorAsyncNavMeshUpdaterTest, post_should_write_generated_tile_to_store) {
    for (const std::string fileHash : { "test_hash", "" }) {
        SCOPED_TRACE(fileHash);
        TileCachedRecastMeshManager recastMeshManager(mSettings.mRecast);
        recastMeshManager.setWorldspace(mWorldspace, nullptr);
        addHeightFieldPlane(recastMeshManager);
        addObject(mBox, recastMeshManager, fileHash);
        const std::filesystem::path folder = TestingOpenMW::currentTestDirPath() / ("navmesh" + fileHash);
        const TilePosition tilePosition{ 0, 0 };
        {
            AsyncNavMeshUpdater updater(
                mSettings, recastMeshManager, mOffMeshConnectionsManager, std::make_unique<NavMeshTileStore>(folder),
                mBudget
            );
            const auto navMeshCacheItem = std::make_shared<GuardedNavMeshCacheItem>(std::size_t{ 1 }, mSettings);
            const std::map<TilePosition, ChangeType> changedTiles{ { tilePosition, ChangeType::add } };
            updater.post(mAgentBounds, navMeshCacheItem, mPlayerTile, mWorldspace, changedTiles);
            updater.wait(WaitConditionType::allJobsDone, &mListener);
            EXPECT_EQ(updater.getStats().mStoreWrites, 1u);
            updater.stop();
        }
        const auto recastMesh = recastMeshManager.getMesh(mWorldspace, tilePosition);
        ASSERT_NE(recastMesh, nullptr);
        const ContentStore::Key key = keyOf(*recastMesh, tilePosition);
        NavMeshTileStore store(folder);
        ASSERT_TRUE(store.holds(key));
        const std::optional<TileMesh> stored = store.read(key);
        ASSERT_TRUE(stored.has_value());
        EXPECT_FALSE(stored->isEmpty());
    }
}

/// **A tile the cache misses is read from the store**: the first updater makes it and writes it; a second, whose
/// cache holds nothing, finds it there and writes nothing. A tile the navigation mesh uses stays in its cache,
/// whatever the budget, so the miss is a new cache's. **A tile that changed after it was first made is asked
/// and written as one first made is**, each in a store of its own.
TEST_F(DetourNavigatorAsyncNavMeshUpdaterTest, post_should_read_from_store_on_cache_miss) {
    mRecastMeshManager.setWorldspace(mWorldspace, nullptr);
    addHeightFieldPlane(mRecastMeshManager);
    for (const ChangeType changeType : { ChangeType::add, ChangeType::update }) {
        SCOPED_TRACE(changeType);
        const std::filesystem::path folder
            = TestingOpenMW::currentTestDirPath() / (changeType == ChangeType::add ? "navmesh-add" : "navmesh-update");
        const std::map<TilePosition, ChangeType> changedTiles{ { TilePosition{ 0, 0 }, changeType } };
        {
            auto store = std::make_unique<NavMeshTileStore>(folder);
            NavMeshTileStore* const storePtr = store.get();
            AsyncNavMeshUpdater updater(
                mSettings, mRecastMeshManager, mOffMeshConnectionsManager, std::move(store), mBudget
            );
            const auto navMeshCacheItem = std::make_shared<GuardedNavMeshCacheItem>(std::size_t{ 1 }, mSettings);
            updater.post(mAgentBounds, navMeshCacheItem, mPlayerTile, mWorldspace, changedTiles);
            updater.wait(WaitConditionType::allJobsDone, &mListener);
            const auto stats = updater.getStats();
            ASSERT_EQ(stats.mCache.mGetCount, 1);
            ASSERT_EQ(stats.mCache.mHitCount, 0);
            ASSERT_TRUE(stats.mStore.has_value());
            ASSERT_EQ(stats.mStore->mReads, 1);
            ASSERT_EQ(stats.mStoreHits, 0);
            ASSERT_EQ(stats.mStoreWrites, 1);
            // The write is the store's own thread's, and done before the second updater reads.
            storePtr->flush();
        }

        AsyncNavMeshUpdater updater(
            mSettings, mRecastMeshManager, mOffMeshConnectionsManager, std::make_unique<NavMeshTileStore>(folder),
            mBudget
        );
        const auto navMeshCacheItem = std::make_shared<GuardedNavMeshCacheItem>(std::size_t{ 1 }, mSettings);
        updater.post(mAgentBounds, navMeshCacheItem, mPlayerTile, mWorldspace, changedTiles);
        updater.wait(WaitConditionType::allJobsDone, &mListener);
        const auto stats = updater.getStats();
        EXPECT_EQ(stats.mCache.mGetCount, 1);
        EXPECT_EQ(stats.mCache.mHitCount, 0);
        ASSERT_TRUE(stats.mStore.has_value());
        EXPECT_EQ(stats.mStore->mReads, 1);
        EXPECT_EQ(stats.mStoreHits, 1);
        EXPECT_EQ(stats.mStoreWrites, 0) << "a tile the store answered is not written again";
    }
}

/// **A tile with no mesh is kept as one**: a box narrower than the actor leaves it nothing to stand on, which
/// the build finds and the store is handed. Posted again the cache answers, and to a second updater the store
/// does, neither building it again; the mesh is laid no tile either time.
TEST_F(DetourNavigatorAsyncNavMeshUpdaterTest, post_should_keep_a_tile_with_no_mesh_as_one) {
    mRecastMeshManager.setWorldspace(mWorldspace, nullptr);
    const btBoxShape pebble{ btVector3(10, 10, 10) };
    addObject(pebble, mRecastMeshManager);
    const TilePosition tilePosition{ 0, 0 };
    const auto recastMesh = mRecastMeshManager.getMesh(mWorldspace, tilePosition);
    ASSERT_NE(recastMesh, nullptr);
    const TileGeometry geometry = gatherGeometry(*recastMesh, tilePosition, mSettings.mRecast);
    ASSERT_FALSE(geometry.isEmpty());
    ASSERT_TRUE(build(geometry, toVoxels(mAgentBounds, mSettings.mRecast).value(), mSettings.mRecast).isEmpty());

    const std::filesystem::path folder = TestingOpenMW::currentTestDirPath() / "navmesh";
    const std::map<TilePosition, ChangeType> changedTiles{ { tilePosition, ChangeType::add } };
    {
        auto store = std::make_unique<NavMeshTileStore>(folder);
        NavMeshTileStore* const storePtr = store.get();
        AsyncNavMeshUpdater updater(
            mSettings, mRecastMeshManager, mOffMeshConnectionsManager, std::move(store), mBudget
        );
        const auto navMeshCacheItem = std::make_shared<GuardedNavMeshCacheItem>(std::size_t{ 1 }, mSettings);
        updater.post(mAgentBounds, navMeshCacheItem, mPlayerTile, mWorldspace, changedTiles);
        updater.wait(WaitConditionType::allJobsDone, &mListener);
        EXPECT_EQ(navMeshCacheItem->lockConst()->getImpl().getTileRefAt(0, 0, 0), 0u);
        {
            const AsyncNavMeshUpdaterStats stats = updater.getStats();
            ASSERT_TRUE(stats.mStore.has_value());
            EXPECT_EQ(stats.mStore->mReads, 1);
            EXPECT_EQ(stats.mStoreHits, 0);
            EXPECT_EQ(stats.mStoreWrites, 1);
            EXPECT_EQ(stats.mCache.mGetCount, 1);
            EXPECT_EQ(stats.mCache.mHitCount, 0);
        }

        updater.post(mAgentBounds, navMeshCacheItem, mPlayerTile, mWorldspace, changedTiles);
        updater.wait(WaitConditionType::allJobsDone, &mListener);
        EXPECT_EQ(navMeshCacheItem->lockConst()->getImpl().getTileRefAt(0, 0, 0), 0u);
        {
            const AsyncNavMeshUpdaterStats stats = updater.getStats();
            EXPECT_EQ(stats.mStore->mReads, 1) << "the cache answered";
            EXPECT_EQ(stats.mStoreWrites, 1);
            EXPECT_EQ(stats.mCache.mGetCount, 2);
            EXPECT_EQ(stats.mCache.mHitCount, 1);
        }
        // The write is the store's own thread's, and done before the second updater reads.
        storePtr->flush();
    }

    AsyncNavMeshUpdater updater(
        mSettings, mRecastMeshManager, mOffMeshConnectionsManager, std::make_unique<NavMeshTileStore>(folder), mBudget
    );
    const auto navMeshCacheItem = std::make_shared<GuardedNavMeshCacheItem>(std::size_t{ 1 }, mSettings);
    updater.post(mAgentBounds, navMeshCacheItem, mPlayerTile, mWorldspace, changedTiles);
    updater.wait(WaitConditionType::allJobsDone, &mListener);
    EXPECT_EQ(navMeshCacheItem->lockConst()->getImpl().getTileRefAt(0, 0, 0), 0u);
    const AsyncNavMeshUpdaterStats stats = updater.getStats();
    ASSERT_TRUE(stats.mStore.has_value());
    EXPECT_EQ(stats.mStore->mReads, 1);
    EXPECT_EQ(stats.mStoreHits, 1);
    EXPECT_EQ(stats.mStoreWrites, 0) << "a tile the store answered is not written again";
}

/// **A tile that holds what moved is never kept**: a box added, told 5 units up and left to rest there stands
/// in a tile first posted after, as new and as changed. The tile is made and stands in the navigation mesh,
/// and the store is asked nothing and handed nothing; the same tile of a box that never moved is written, which
/// `post_should_write_generated_tile_to_store` holds.
TEST_F(DetourNavigatorAsyncNavMeshUpdaterTest, post_should_keep_no_tile_that_holds_what_moved) {
    mRecastMeshManager.setWorldspace(mWorldspace, nullptr);
    addHeightFieldPlane(mRecastMeshManager);
    addObject(mBox, mRecastMeshManager);
    ASSERT_TRUE(mRecastMeshManager.updateObject(
        ObjectId(&mBox), btTransform(btMatrix3x3::getIdentity(), btVector3(0, 0, 5)), AreaType_ground, nullptr
    ));
    letRest(mRecastMeshManager);
    const TilePosition tilePosition{ 0, 0 };
    const auto recastMesh = mRecastMeshManager.getMesh(mWorldspace, tilePosition);
    ASSERT_NE(recastMesh, nullptr);
    ASSERT_TRUE(recastMesh->holdsMoved());

    const std::filesystem::path folder = TestingOpenMW::currentTestDirPath() / "navmesh";
    for (const ChangeType changeType : { ChangeType::add, ChangeType::update }) {
        SCOPED_TRACE(changeType);
        AsyncNavMeshUpdater updater(
            mSettings, mRecastMeshManager, mOffMeshConnectionsManager, std::make_unique<NavMeshTileStore>(folder),
            mBudget
        );
        const auto navMeshCacheItem = std::make_shared<GuardedNavMeshCacheItem>(std::size_t{ 1 }, mSettings);
        const std::map<TilePosition, ChangeType> changedTiles{ { tilePosition, changeType } };
        updater.post(mAgentBounds, navMeshCacheItem, mPlayerTile, mWorldspace, changedTiles);
        updater.wait(WaitConditionType::allJobsDone, &mListener);
        EXPECT_NE(navMeshCacheItem->lockConst()->getImpl().getTileRefAt(0, 0, 0), 0u);
        const auto stats = updater.getStats();
        ASSERT_TRUE(stats.mStore.has_value());
        EXPECT_EQ(stats.mStore->mReads, 0);
        EXPECT_EQ(stats.mStoreWrites, 0);
        EXPECT_EQ(stats.mCache.mNavMeshCacheSize, 0u) << "nor in the cache, under a key no tile is asked by again";
        updater.stop();
        NavMeshTileStore store(folder);
        EXPECT_FALSE(store.holds(keyOf(*recastMesh, tilePosition)));
    }
}

TEST_F(DetourNavigatorAsyncNavMeshUpdaterTest, on_changing_player_tile_post_should_remove_tiles_out_of_range) {
    mRecastMeshManager.setWorldspace(mWorldspace, nullptr);
    addHeightFieldPlane(mRecastMeshManager);
    AsyncNavMeshUpdater updater(mSettings, mRecastMeshManager, mOffMeshConnectionsManager, nullptr, mBudget);
    const auto navMeshCacheItem = std::make_shared<GuardedNavMeshCacheItem>(std::size_t{ 1 }, mSettings);
    const std::map<TilePosition, ChangeType> changedTilesAdd{ { TilePosition{ 0, 0 }, ChangeType::add } };
    updater.post(mAgentBounds, navMeshCacheItem, mPlayerTile, mWorldspace, changedTilesAdd);
    updater.wait(WaitConditionType::allJobsDone, &mListener);
    ASSERT_NE(navMeshCacheItem->lockConst()->getImpl().getTileRefAt(0, 0, 0), 0u);
    const std::map<TilePosition, ChangeType> changedTilesRemove{ { TilePosition{ 0, 0 }, ChangeType::remove } };
    const TilePosition playerTile(100, 100);
    updater.post(mAgentBounds, navMeshCacheItem, playerTile, mWorldspace, changedTilesRemove);
    updater.wait(WaitConditionType::allJobsDone, &mListener);
    EXPECT_EQ(navMeshCacheItem->lockConst()->getImpl().getTileRefAt(0, 0, 0), 0u);
}

// Timed by a clock the test moves, so the tiles posted again stand within the interval of their last
// update however long the first batch took to build: on the wall clock, a slow runner under
// ThreadSanitizer built it for longer than the interval, and no tile was delayed.
TEST_F(DetourNavigatorAsyncNavMeshUpdaterTest, repeated_tile_updates_should_be_delayed) {
    mRecastMeshManager.setWorldspace(mWorldspace, nullptr);

    mSettings.mMaxTilesNumber = 9;
    mSettings.mMinUpdateInterval = std::chrono::milliseconds(250);

    ManualClock clock;
    AsyncNavMeshUpdater updater(mSettings, mRecastMeshManager, mOffMeshConnectionsManager, nullptr, mBudget, clock);
    const auto navMeshCacheItem = std::make_shared<GuardedNavMeshCacheItem>(std::size_t{ 1 }, mSettings);

    std::map<TilePosition, ChangeType> changedTiles;

    for (std::int32_t x = -3; x <= 3; ++x) {
        for (std::int32_t y = -3; y <= 3; ++y) {
            changedTiles.emplace(TilePosition{ x, y }, ChangeType::update);
        }
    }

    updater.post(mAgentBounds, navMeshCacheItem, mPlayerTile, mWorldspace, changedTiles);

    updater.wait(WaitConditionType::allJobsDone, &mListener);

    {
        const AsyncNavMeshUpdaterStats stats = updater.getStats();
        EXPECT_EQ(stats.mJobs, 0);
        EXPECT_EQ(stats.mWaiting.mDelayed, 0);
    }

    updater.post(mAgentBounds, navMeshCacheItem, mPlayerTile, mWorldspace, changedTiles);

    {
        const AsyncNavMeshUpdaterStats stats = updater.getStats();
        EXPECT_EQ(stats.mJobs, 49);
        EXPECT_EQ(stats.mWaiting.mDelayed, 49);
    }

    clock.advance(mSettings.mMinUpdateInterval);
    updater.wait(WaitConditionType::allJobsDone, &mListener);

    {
        const AsyncNavMeshUpdaterStats stats = updater.getStats();
        EXPECT_EQ(stats.mJobs, 0);
        EXPECT_EQ(stats.mWaiting.mDelayed, 0);
    }

    // Posted again once the interval has passed since they were built, none is delayed.
    clock.advance(mSettings.mMinUpdateInterval);
    updater.post(mAgentBounds, navMeshCacheItem, mPlayerTile, mWorldspace, changedTiles);
    EXPECT_EQ(updater.getStats().mWaiting.mDelayed, 0);
    updater.wait(WaitConditionType::allJobsDone, &mListener);
    EXPECT_EQ(updater.getStats().mJobs, 0);
}

TEST_F(DetourNavigatorAsyncNavMeshUpdaterTest, should_write_debug_recast_mesh) {
    mRecastMeshManager.setWorldspace(mWorldspace, nullptr);
    addHeightFieldPlane(mRecastMeshManager);
    mSettings.mEnableWriteRecastMeshToFile = true;
    const std::filesystem::path dir = TestingOpenMW::currentTestDirPath();
    mSettings.mRecastMeshPathPrefix = Files::pathToUnicodeString(dir) + "/";
    Log(Debug::Verbose) << mSettings.mRecastMeshPathPrefix;
    AsyncNavMeshUpdater updater(mSettings, mRecastMeshManager, mOffMeshConnectionsManager, nullptr, mBudget);
    const auto navMeshCacheItem = std::make_shared<GuardedNavMeshCacheItem>(std::size_t{ 1 }, mSettings);
    const std::map<TilePosition, ChangeType> changedTiles{ { TilePosition{ 0, 0 }, ChangeType::add } };
    updater.post(mAgentBounds, navMeshCacheItem, mPlayerTile, mWorldspace, changedTiles);
    updater.wait(WaitConditionType::allJobsDone, &mListener);
    EXPECT_TRUE(std::filesystem::exists(dir / "0.0.recastmesh.obj"));
}

TEST_F(DetourNavigatorAsyncNavMeshUpdaterTest, should_write_debug_recast_mesh_with_revision) {
    mRecastMeshManager.setWorldspace(mWorldspace, nullptr);
    addHeightFieldPlane(mRecastMeshManager);
    mSettings.mEnableWriteRecastMeshToFile = true;
    mSettings.mEnableRecastMeshFileNameRevision = true;
    const std::filesystem::path dir = TestingOpenMW::currentTestDirPath();
    mSettings.mRecastMeshPathPrefix = Files::pathToUnicodeString(dir) + "/";
    Log(Debug::Verbose) << mSettings.mRecastMeshPathPrefix;
    AsyncNavMeshUpdater updater(mSettings, mRecastMeshManager, mOffMeshConnectionsManager, nullptr, mBudget);
    const auto navMeshCacheItem = std::make_shared<GuardedNavMeshCacheItem>(std::size_t{ 1 }, mSettings);
    const std::map<TilePosition, ChangeType> changedTiles{ { TilePosition{ 0, 0 }, ChangeType::add } };
    updater.post(mAgentBounds, navMeshCacheItem, mPlayerTile, mWorldspace, changedTiles);
    updater.wait(WaitConditionType::allJobsDone, &mListener);
    EXPECT_TRUE(std::filesystem::exists(dir / "0.0.recastmesh.1.2.obj"));
}

TEST_F(DetourNavigatorAsyncNavMeshUpdaterTest, writing_recast_mesh_to_absent_file_should_not_fail_tile_generation) {
    mRecastMeshManager.setWorldspace(mWorldspace, nullptr);
    addHeightFieldPlane(mRecastMeshManager);
    mSettings.mEnableWriteRecastMeshToFile = true;
    const std::filesystem::path dir = TestingOpenMW::currentTestDirPath() / "absent";
    mSettings.mRecastMeshPathPrefix = Files::pathToUnicodeString(dir) + "/";
    Log(Debug::Verbose) << mSettings.mRecastMeshPathPrefix;
    AsyncNavMeshUpdater updater(mSettings, mRecastMeshManager, mOffMeshConnectionsManager, nullptr, mBudget);
    const auto navMeshCacheItem = std::make_shared<GuardedNavMeshCacheItem>(std::size_t{ 1 }, mSettings);
    const std::map<TilePosition, ChangeType> changedTiles{ { TilePosition{ 0, 0 }, ChangeType::add } };
    updater.post(mAgentBounds, navMeshCacheItem, mPlayerTile, mWorldspace, changedTiles);
    updater.wait(WaitConditionType::allJobsDone, &mListener);
    EXPECT_NE(navMeshCacheItem->lockConst()->getImpl().getTileRefAt(0, 0, 0), 0u);
    EXPECT_FALSE(std::filesystem::exists(dir));
}

TEST_F(DetourNavigatorAsyncNavMeshUpdaterTest, should_write_debug_navmesh) {
    mRecastMeshManager.setWorldspace(mWorldspace, nullptr);
    addHeightFieldPlane(mRecastMeshManager);
    mSettings.mEnableWriteNavMeshToFile = true;
    const std::filesystem::path dir = TestingOpenMW::currentTestDirPath();
    mSettings.mNavMeshPathPrefix = Files::pathToUnicodeString(dir) + "/";
    Log(Debug::Verbose) << mSettings.mRecastMeshPathPrefix;
    AsyncNavMeshUpdater updater(mSettings, mRecastMeshManager, mOffMeshConnectionsManager, nullptr, mBudget);
    const auto navMeshCacheItem = std::make_shared<GuardedNavMeshCacheItem>(std::size_t{ 1 }, mSettings);
    const std::map<TilePosition, ChangeType> changedTiles{ { TilePosition{ 0, 0 }, ChangeType::add } };
    updater.post(mAgentBounds, navMeshCacheItem, mPlayerTile, mWorldspace, changedTiles);
    updater.wait(WaitConditionType::allJobsDone, &mListener);
    EXPECT_TRUE(std::filesystem::exists(dir / "all_tiles_navmesh.bin"));
}

TEST_F(DetourNavigatorAsyncNavMeshUpdaterTest, should_write_debug_navmesh_with_revision) {
    mRecastMeshManager.setWorldspace(mWorldspace, nullptr);
    addHeightFieldPlane(mRecastMeshManager);
    mSettings.mEnableWriteNavMeshToFile = true;
    mSettings.mEnableNavMeshFileNameRevision = true;
    const std::filesystem::path dir = TestingOpenMW::currentTestDirPath();
    mSettings.mNavMeshPathPrefix = Files::pathToUnicodeString(dir) + "/";
    Log(Debug::Verbose) << mSettings.mRecastMeshPathPrefix;
    AsyncNavMeshUpdater updater(mSettings, mRecastMeshManager, mOffMeshConnectionsManager, nullptr, mBudget);
    const auto navMeshCacheItem = std::make_shared<GuardedNavMeshCacheItem>(std::size_t{ 1 }, mSettings);
    const std::map<TilePosition, ChangeType> changedTiles{ { TilePosition{ 0, 0 }, ChangeType::add } };
    updater.post(mAgentBounds, navMeshCacheItem, mPlayerTile, mWorldspace, changedTiles);
    updater.wait(WaitConditionType::allJobsDone, &mListener);
    EXPECT_TRUE(std::filesystem::exists(dir / "all_tiles_navmesh.1.1.bin"));
}

TEST_F(DetourNavigatorAsyncNavMeshUpdaterTest, writing_navmesh_to_absent_file_should_not_fail_tile_generation) {
    mRecastMeshManager.setWorldspace(mWorldspace, nullptr);
    addHeightFieldPlane(mRecastMeshManager);
    mSettings.mEnableWriteNavMeshToFile = true;
    const std::filesystem::path dir = TestingOpenMW::currentTestDirPath() / "absent";
    mSettings.mNavMeshPathPrefix = Files::pathToUnicodeString(dir) + "/";
    Log(Debug::Verbose) << mSettings.mRecastMeshPathPrefix;
    AsyncNavMeshUpdater updater(mSettings, mRecastMeshManager, mOffMeshConnectionsManager, nullptr, mBudget);
    const auto navMeshCacheItem = std::make_shared<GuardedNavMeshCacheItem>(std::size_t{ 1 }, mSettings);
    const std::map<TilePosition, ChangeType> changedTiles{ { TilePosition{ 0, 0 }, ChangeType::add } };
    updater.post(mAgentBounds, navMeshCacheItem, mPlayerTile, mWorldspace, changedTiles);
    updater.wait(WaitConditionType::allJobsDone, &mListener);
    EXPECT_NE(navMeshCacheItem->lockConst()->getImpl().getTileRefAt(0, 0, 0), 0u);
    EXPECT_FALSE(std::filesystem::exists(dir));
}

/// **A mesh's tile is told by the mesh and the position**: the same mesh through two pointers is one mesh, two
/// meshes differ at one position, and a mesh that is gone differs from one made after it, its key holding
/// what it is told by.
TEST(DetourNavigatorMeshTileTest, should_be_told_by_its_mesh_and_its_position) {
    const Settings settings = makeSettings();
    const auto isSame = [](const MeshTile& lhs, const MeshTile& rhs) { return !(lhs < rhs) && !(rhs < lhs); };
    const auto first = std::make_shared<GuardedNavMeshCacheItem>(std::size_t{ 1 }, settings);
    const auto second = std::make_shared<GuardedNavMeshCacheItem>(std::size_t{ 1 }, settings);
    const MeshTile tile{ .mNavMeshCacheItem = first, .mPosition = TilePosition(1, 0) };
    const MeshTile again{ .mNavMeshCacheItem = std::weak_ptr<GuardedNavMeshCacheItem>(first),
        .mPosition = TilePosition(1, 0) };
    const MeshTile ofSecond{ .mNavMeshCacheItem = second, .mPosition = TilePosition(1, 0) };
    const MeshTile next{ .mNavMeshCacheItem = first, .mPosition = TilePosition(2, 0) };
    const MeshTile ofNone{ .mNavMeshCacheItem = {}, .mPosition = TilePosition(1, 0) };
    const MeshTile ofNoneAgain{ .mNavMeshCacheItem = {}, .mPosition = TilePosition(1, 0) };

    EXPECT_TRUE(isSame(tile, again));
    EXPECT_FALSE(isSame(tile, ofSecond));
    EXPECT_NE(tile < ofSecond, ofSecond < tile);
    EXPECT_TRUE(tile < next);
    EXPECT_FALSE(next < tile);
    EXPECT_TRUE(isSame(ofNone, ofNoneAgain));
    EXPECT_FALSE(isSame(tile, ofNone));

    auto gone = std::make_shared<GuardedNavMeshCacheItem>(std::size_t{ 1 }, settings);
    const MeshTile ofGone{ .mNavMeshCacheItem = gone, .mPosition = TilePosition(1, 0) };
    gone.reset();
    ASSERT_TRUE(ofGone.mNavMeshCacheItem.expired());
    const auto after = std::make_shared<GuardedNavMeshCacheItem>(std::size_t{ 1 }, settings);
    const MeshTile ofAfter{ .mNavMeshCacheItem = after, .mPosition = TilePosition(1, 0) };
    EXPECT_FALSE(isSame(ofGone, ofAfter));
}

struct DetourNavigatorSpatialJobQueueTest : Test {
    const AgentBounds mAgentBounds{ .mShapeType = CollisionShapeType::Aabb, .mHalfExtents = osg::Vec3f(1, 1, 1) };
    const std::shared_ptr<GuardedNavMeshCacheItem> mNavMeshCacheItemPtr;
    const std::weak_ptr<GuardedNavMeshCacheItem> mNavMeshCacheItem = mNavMeshCacheItemPtr;
    const ESM::RefId mWorldspace = ESM::RefId::stringRefId("worldspace");
    const TilePosition mChangedTile{ 0, 0 };
    const std::chrono::steady_clock::time_point mProcessTime{};
    const TilePosition mPlayerTile{ 0, 0 };
    const std::int32_t mMaxTiles = 9;
};

TEST_F(DetourNavigatorSpatialJobQueueTest, should_store_multiple_jobs_per_tile) {
    std::list<Job> jobs;
    SpatialJobQueue queue;

    const ESM::RefId worldspace1 = ESM::RefId::stringRefId("worldspace1");
    const ESM::RefId worldspace2 = ESM::RefId::stringRefId("worldspace2");

    queue.push(jobs.emplace(
        jobs.end(), mAgentBounds, mNavMeshCacheItem, worldspace1, mChangedTile, ChangeType::remove, mProcessTime
    ));
    queue.push(jobs.emplace(
        jobs.end(), mAgentBounds, mNavMeshCacheItem, worldspace2, mChangedTile, ChangeType::update, mProcessTime
    ));

    ASSERT_EQ(queue.size(), 2);

    const auto job1 = queue.pop(mChangedTile);
    ASSERT_TRUE(job1.has_value());
    EXPECT_EQ((*job1)->mWorldspace, worldspace1);

    const auto job2 = queue.pop(mChangedTile);
    ASSERT_TRUE(job2.has_value());
    EXPECT_EQ((*job2)->mWorldspace, worldspace2);

    EXPECT_EQ(queue.size(), 0);
}

struct DetourNavigatorJobQueueTest : DetourNavigatorSpatialJobQueueTest {
    /// The time a test asks the queue at where it states none of its own: every job's `mProcessTime`, so no
    /// job is delayed.
    const std::chrono::steady_clock::time_point mNow = mProcessTime;
};

TEST_F(DetourNavigatorJobQueueTest, pop_should_return_nullptr_from_empty) {
    JobQueue queue;
    ASSERT_FALSE(queue.hasJob(mNow));
    ASSERT_FALSE(queue.pop(mPlayerTile, mNow).has_value());
}

TEST_F(DetourNavigatorJobQueueTest, push_on_change_type_remove_should_add_to_removing) {
    const std::chrono::steady_clock::time_point processTime{};

    std::list<Job> jobs;
    const auto job = jobs.emplace(
        jobs.end(), mAgentBounds, mNavMeshCacheItem, mWorldspace, mChangedTile, ChangeType::remove, processTime
    );

    JobQueue queue;
    queue.push(job, mNow);

    EXPECT_EQ(queue.getStats().mRemoving, 1);
}

TEST_F(DetourNavigatorJobQueueTest, pop_should_return_last_removing) {
    std::list<Job> jobs;
    JobQueue queue;

    queue.push(
        jobs.emplace(
            jobs.end(), mAgentBounds, mNavMeshCacheItem, mWorldspace, TilePosition(0, 0), ChangeType::remove,
            mProcessTime
        ),
        mNow
    );
    queue.push(
        jobs.emplace(
            jobs.end(), mAgentBounds, mNavMeshCacheItem, mWorldspace, TilePosition(1, 0), ChangeType::remove,
            mProcessTime
        ),
        mNow
    );

    ASSERT_TRUE(queue.hasJob(mNow));
    const auto job = queue.pop(mPlayerTile, mNow);
    ASSERT_TRUE(job.has_value());
    EXPECT_EQ((*job)->mChangedTile, TilePosition(1, 0));
}

TEST_F(DetourNavigatorJobQueueTest, push_on_change_type_not_remove_should_add_to_updating) {
    std::list<Job> jobs;
    const auto job = jobs.emplace(
        jobs.end(), mAgentBounds, mNavMeshCacheItem, mWorldspace, mChangedTile, ChangeType::update, mProcessTime
    );

    JobQueue queue;
    queue.push(job, mNow);

    EXPECT_EQ(queue.getStats().mUpdating, 1);
}

TEST_F(DetourNavigatorJobQueueTest, pop_should_return_nearest_to_player_tile) {
    std::list<Job> jobs;

    JobQueue queue;
    queue.push(
        jobs.emplace(
            jobs.end(), mAgentBounds, mNavMeshCacheItem, mWorldspace, TilePosition(0, 0), ChangeType::update,
            mProcessTime
        ),
        mNow
    );
    queue.push(
        jobs.emplace(
            jobs.end(), mAgentBounds, mNavMeshCacheItem, mWorldspace, TilePosition(1, 0), ChangeType::update,
            mProcessTime
        ),
        mNow
    );

    ASSERT_TRUE(queue.hasJob(mNow));
    const auto job = queue.pop(TilePosition(1, 0), mNow);
    ASSERT_TRUE(job.has_value());
    EXPECT_EQ((*job)->mChangedTile, TilePosition(1, 0));
}

/// **A tile a wait would stand on goes before every other, however near**: a tile the mesh lacks nearer the
/// player than the queue's distance by the sum of the axes, the nearest of them first, and then the rest by the
/// straight line as before. From the player at the origin (1, 0) is 1 away either way, (2, 2) 2.83 by the
/// straight line and 4 by the sum, (3, 2) 3.61 and 5, (4, 0) 4 and 4.
TEST_F(DetourNavigatorJobQueueTest, pop_should_return_absent_tiles_within_the_distance_before_nearer_ones) {
    struct Case {
        std::string_view mName;
        std::int32_t mDistance;
        std::vector<TilePosition> mPresent;
        std::array<TilePosition, 4> mOrder;
    };

    const std::array<Case, 5> cases{ {
        { "no distance", 0, {}, { { { 1, 0 }, { 2, 2 }, { 3, 2 }, { 4, 0 } } } },
        { "the mesh lacks all within 5", 5, {}, { { { 1, 0 }, { 2, 2 }, { 4, 0 }, { 3, 2 } } } },
        { "the nearest present", 5, { { 1, 0 } }, { { { 2, 2 }, { 4, 0 }, { 1, 0 }, { 3, 2 } } } },
        { "one farther", 6, { { 1, 0 } }, { { { 2, 2 }, { 3, 2 }, { 4, 0 }, { 1, 0 } } } },
        { "one nearer", 4, { { 1, 0 } }, { { { 1, 0 }, { 2, 2 }, { 3, 2 }, { 4, 0 } } } },
    } };
    for (const Case& expected : cases) {
        SCOPED_TRACE(expected.mName);
        std::list<Job> jobs;
        JobQueue queue(expected.mDistance);
        for (const TilePosition& tile :
            { TilePosition(4, 0), TilePosition(1, 0), TilePosition(3, 2), TilePosition(2, 2) }) {
            const auto job = jobs.emplace(
                jobs.end(), mAgentBounds, mNavMeshCacheItem, mWorldspace, tile, ChangeType::update, mProcessTime
            );
            job->mAbsentTile = std::ranges::find(expected.mPresent, tile) == expected.mPresent.end();
            queue.push(job, mNow);
        }

        for (const TilePosition& tile : expected.mOrder) {
            const auto job = queue.pop(mPlayerTile, mNow);
            ASSERT_TRUE(job.has_value());
            EXPECT_EQ((*job)->mChangedTile, tile);
        }
        EXPECT_FALSE(queue.pop(mPlayerTile, mNow).has_value());
        EXPECT_EQ(queue.getStats().mUpdating, 0);
    }
}

/// **Of a tile's jobs the one a wait would stand on goes first**: a tile one size of actor has and another
/// lacks, the first's job queued ahead, with a tile the mesh has nearer still; a removal goes before any, as it
/// frees the mesh a tile to lay; and a tile past the range a change of the player's tile leaves takes its
/// absent job out with it.
TEST_F(DetourNavigatorJobQueueTest, pop_should_return_a_tiles_absent_job_before_its_others_and_after_a_removal) {
    const AgentBounds lacking{ .mShapeType = CollisionShapeType::Aabb, .mHalfExtents = osg::Vec3f(2, 2, 2) };
    std::list<Job> jobs;
    JobQueue queue(5);
    const auto push = [&](const AgentBounds& agent, const TilePosition tile, const ChangeType type, const bool absent) {
        const auto job = jobs.emplace(jobs.end(), agent, mNavMeshCacheItem, mWorldspace, tile, type, mProcessTime);
        job->mAbsentTile = absent;
        queue.push(job, mNow);
    };
    push(mAgentBounds, TilePosition(0, 0), ChangeType::update, false);
    push(mAgentBounds, TilePosition(1, 0), ChangeType::update, false);
    push(lacking, TilePosition(1, 0), ChangeType::update, true);
    push(mAgentBounds, TilePosition(9, 9), ChangeType::remove, false);

    const auto removal = queue.pop(mPlayerTile, mNow);
    ASSERT_TRUE(removal.has_value());
    EXPECT_EQ((*removal)->mChangedTile, TilePosition(9, 9));
    const auto first = queue.pop(mPlayerTile, mNow);
    ASSERT_TRUE(first.has_value());
    EXPECT_EQ((*first)->mChangedTile, TilePosition(1, 0));
    EXPECT_EQ((*first)->mAgentBounds, lacking);
    const auto second = queue.pop(mPlayerTile, mNow);
    ASSERT_TRUE(second.has_value());
    EXPECT_EQ((*second)->mChangedTile, TilePosition(0, 0));
    const auto third = queue.pop(mPlayerTile, mNow);
    ASSERT_TRUE(third.has_value());
    EXPECT_EQ((*third)->mChangedTile, TilePosition(1, 0));
    EXPECT_EQ((*third)->mAgentBounds, mAgentBounds);
    EXPECT_EQ(queue.getStats().mUpdating, 0);

    push(lacking, TilePosition(1, 0), ChangeType::update, true);
    queue.update(TilePosition(100, 100), mMaxTiles, mNow);
    EXPECT_EQ(queue.getStats().mUpdating, 0);
    EXPECT_EQ(queue.getStats().mRemoving, 1);
    push(mAgentBounds, TilePosition(100, 100), ChangeType::update, false);
    const auto removed = queue.pop(TilePosition(1, 0), mNow);
    ASSERT_TRUE(removed.has_value());
    EXPECT_EQ((*removed)->mChangeType, ChangeType::remove);
    const auto left = queue.pop(TilePosition(1, 0), mNow);
    ASSERT_TRUE(left.has_value());
    EXPECT_EQ((*left)->mChangedTile, TilePosition(100, 100));
}

/// **A held job is no job to take until it is taken out**, whatever the time, and is handed back for its own
/// tile and no other's, nor another mesh's at the same position, once.
TEST_F(DetourNavigatorJobQueueTest, held_job_should_be_taken_by_its_tile_alone) {
    const Settings settings = makeSettings();
    const auto otherMesh = std::make_shared<GuardedNavMeshCacheItem>(std::size_t{ 1 }, settings);
    std::list<Job> jobs;
    const auto job = jobs.emplace(
        jobs.end(), mAgentBounds, mNavMeshCacheItem, mWorldspace, TilePosition(1, 0), ChangeType::update, mProcessTime
    );
    const std::chrono::steady_clock::time_point later = mNow + std::chrono::hours(1);

    JobQueue queue;
    queue.hold(job);
    EXPECT_FALSE(queue.hasJob(later));
    EXPECT_FALSE(queue.pop(mPlayerTile, later).has_value());

    EXPECT_FALSE(queue.takeHeld({ mNavMeshCacheItem, TilePosition(2, 0) }).has_value());
    EXPECT_FALSE(queue.takeHeld({ otherMesh, TilePosition(1, 0) }).has_value());
    const std::optional<JobIt> taken
        = queue.takeHeld({ .mNavMeshCacheItem = mNavMeshCacheItem, .mPosition = TilePosition(1, 0) });
    ASSERT_TRUE(taken.has_value());
    EXPECT_EQ(*taken, job);
    EXPECT_FALSE(queue.takeHeld({ mNavMeshCacheItem, TilePosition(1, 0) }).has_value());
}

/// **A flush takes out of their delay the jobs a wait stands on, and no other, and those it leaves come due
/// each at its own time**: with a distance of 3 and the player at the origin, (1, 0) lacked by its mesh is 1
/// away and goes; (2, 1), lacked, is 3 away, where the wait's reach ends, and stays; (0, 1) and (0, 2), which
/// their meshes hold, stay. They are due in 1, 2, 3 and 4 s. The one flushed is put off by nothing when it is
/// pushed again, as the store's reader pushes it.
TEST_F(DetourNavigatorJobQueueTest, flush_should_take_absent_tiles_within_the_distance_out_of_their_delay) {
    const auto in = [&](const std::int64_t seconds) { return mNow + std::chrono::seconds(seconds); };

    std::list<Job> jobs;
    JobQueue queue(3);
    const auto delay = [&](const TilePosition& tile, bool absentTile, const std::int64_t seconds) {
        const auto job = jobs.emplace(
            jobs.end(), mAgentBounds, mNavMeshCacheItem, mWorldspace, tile, ChangeType::update, in(seconds)
        );
        job->mAbsentTile = absentTile;
        queue.push(job, mNow);
        return job;
    };
    const auto near = delay(TilePosition(1, 0), true, 1);
    delay(TilePosition(2, 1), true, 2);
    delay(TilePosition(0, 1), false, 3);
    delay(TilePosition(0, 2), false, 4);
    ASSERT_EQ(queue.getStats().mDelayed, 4);
    ASSERT_FALSE(queue.hasJob(mNow));

    EXPECT_TRUE(queue.flush(mPlayerTile));
    EXPECT_EQ(queue.getStats().mDelayed, 3);
    EXPECT_EQ(queue.getStats().mUpdating, 1);
    EXPECT_FALSE(queue.flush(mPlayerTile));

    const auto flushed = queue.pop(mPlayerTile, mNow);
    ASSERT_TRUE(flushed.has_value());
    EXPECT_EQ(*flushed, near);
    EXPECT_FALSE(queue.pop(mPlayerTile, mNow).has_value());
    queue.push(near, mNow);
    EXPECT_EQ(queue.getStats().mDelayed, 3);
    EXPECT_EQ(queue.getStats().mUpdating, 1);
    EXPECT_EQ(queue.pop(mPlayerTile, mNow), near);

    EXPECT_FALSE(queue.hasJob(in(1)));
    for (const auto& [seconds, tile] : { std::pair(std::int64_t{ 2 }, TilePosition(2, 1)),
             std::pair(std::int64_t{ 3 }, TilePosition(0, 1)), std::pair(std::int64_t{ 4 }, TilePosition(0, 2)) }) {
        SCOPED_TRACE(seconds);
        ASSERT_TRUE(queue.hasJob(in(seconds)));
        const auto job = queue.pop(mPlayerTile, in(seconds));
        ASSERT_TRUE(job.has_value());
        EXPECT_EQ((*job)->mChangedTile, tile);
        EXPECT_FALSE(queue.hasJob(in(seconds)));
    }
}

TEST_F(DetourNavigatorJobQueueTest, push_on_processing_time_more_than_now_should_add_to_delayed) {
    const std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now();
    const std::chrono::steady_clock::time_point processTime = now + std::chrono::seconds(1);

    std::list<Job> jobs;
    const auto job = jobs.emplace(
        jobs.end(), mAgentBounds, mNavMeshCacheItem, mWorldspace, mChangedTile, ChangeType::update, processTime
    );

    JobQueue queue;
    queue.push(job, now);

    EXPECT_EQ(queue.getStats().mDelayed, 1);
}

TEST_F(DetourNavigatorJobQueueTest, pop_should_return_when_delayed_job_is_ready) {
    const std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now();
    const std::chrono::steady_clock::time_point processTime = now + std::chrono::seconds(1);

    std::list<Job> jobs;
    const auto job = jobs.emplace(
        jobs.end(), mAgentBounds, mNavMeshCacheItem, mWorldspace, mChangedTile, ChangeType::update, processTime
    );

    JobQueue queue;
    queue.push(job, now);

    ASSERT_FALSE(queue.hasJob(now));
    ASSERT_FALSE(queue.pop(mPlayerTile, now).has_value());

    ASSERT_TRUE(queue.hasJob(processTime));
    EXPECT_TRUE(queue.pop(mPlayerTile, processTime).has_value());
}

/// **A delayed job comes due at its own time, whichever was pushed first**: (1, 0) due in 2 s, then (2, 0) due
/// in 1 s, then (3, 0) due in 3 s. In the order they were pushed the second waited for the first.
TEST_F(DetourNavigatorJobQueueTest, pop_should_return_a_delayed_job_due_before_one_pushed_ahead_of_it) {
    const auto in = [&](const std::int64_t seconds) { return mNow + std::chrono::seconds(seconds); };

    std::list<Job> jobs;
    JobQueue queue;
    for (const auto& [tile, due] : { std::pair(TilePosition(1, 0), in(2)), std::pair(TilePosition(2, 0), in(1)),
             std::pair(TilePosition(3, 0), in(3)) }) {
        queue.push(
            jobs.emplace(jobs.end(), mAgentBounds, mNavMeshCacheItem, mWorldspace, tile, ChangeType::update, due), mNow
        );
    }
    ASSERT_EQ(queue.getStats().mDelayed, 3);

    EXPECT_FALSE(queue.hasJob(mNow));
    for (const auto& [seconds, tile] : { std::pair(std::int64_t{ 1 }, TilePosition(2, 0)),
             std::pair(std::int64_t{ 2 }, TilePosition(1, 0)), std::pair(std::int64_t{ 3 }, TilePosition(3, 0)) }) {
        SCOPED_TRACE(seconds);
        ASSERT_TRUE(queue.hasJob(in(seconds)));
        const auto job = queue.pop(mPlayerTile, in(seconds));
        ASSERT_TRUE(job.has_value());
        EXPECT_EQ((*job)->mChangedTile, tile);
        EXPECT_FALSE(queue.hasJob(in(seconds)));
        EXPECT_FALSE(queue.pop(mPlayerTile, in(seconds)).has_value());
    }
}

TEST_F(DetourNavigatorJobQueueTest, pop_should_return_ready_delayed_nearer_to_player_before_farther_updating) {
    const std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now();
    const std::chrono::steady_clock::time_point processTime = now + std::chrono::seconds(1);

    std::list<Job> jobs;
    JobQueue queue;
    queue.push(
        jobs.emplace(
            jobs.end(), mAgentBounds, mNavMeshCacheItem, mWorldspace, TilePosition(5, 0), ChangeType::update,
            mProcessTime
        ),
        now
    );
    queue.push(
        jobs.emplace(
            jobs.end(), mAgentBounds, mNavMeshCacheItem, mWorldspace, TilePosition(0, 0), ChangeType::update,
            processTime
        ),
        now
    );

    // Before it is due, the delayed job waits and the farther one goes.
    const auto early = queue.pop(mPlayerTile, now);
    ASSERT_TRUE(early.has_value());
    EXPECT_EQ((*early)->mChangedTile, TilePosition(5, 0));

    queue.push(
        jobs.emplace(
            jobs.end(), mAgentBounds, mNavMeshCacheItem, mWorldspace, TilePosition(5, 0), ChangeType::update,
            mProcessTime
        ),
        now
    );
    const auto due = queue.pop(mPlayerTile, processTime);
    ASSERT_TRUE(due.has_value());
    EXPECT_EQ((*due)->mChangedTile, TilePosition(0, 0));
    EXPECT_EQ(queue.getStats().mDelayed, 0);
    EXPECT_EQ(queue.getStats().mUpdating, 1);
}

TEST_F(DetourNavigatorJobQueueTest, update_should_move_ready_delayed_to_updating) {
    const std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now();
    const std::chrono::steady_clock::time_point processTime = now + std::chrono::seconds(1);

    std::list<Job> jobs;
    const auto job = jobs.emplace(
        jobs.end(), mAgentBounds, mNavMeshCacheItem, mWorldspace, mChangedTile, ChangeType::update, processTime
    );

    JobQueue queue;
    queue.push(job, now);

    ASSERT_EQ(queue.getStats().mDelayed, 1);

    queue.update(mPlayerTile, mMaxTiles, processTime);

    EXPECT_EQ(queue.getStats().mDelayed, 0);
    EXPECT_EQ(queue.getStats().mUpdating, 1);
}

TEST_F(DetourNavigatorJobQueueTest, update_should_move_ready_delayed_to_removing_when_out_of_range) {
    const std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now();
    const std::chrono::steady_clock::time_point processTime = now + std::chrono::seconds(1);

    std::list<Job> jobs;
    const auto job = jobs.emplace(
        jobs.end(), mAgentBounds, mNavMeshCacheItem, mWorldspace, mChangedTile, ChangeType::update, processTime
    );

    JobQueue queue;
    queue.push(job, now);

    ASSERT_EQ(queue.getStats().mDelayed, 1);

    queue.update(TilePosition(10, 10), mMaxTiles, processTime);

    EXPECT_EQ(queue.getStats().mDelayed, 0);
    EXPECT_EQ(queue.getStats().mRemoving, 1);
    EXPECT_EQ(job->mChangeType, ChangeType::remove);
}

TEST_F(DetourNavigatorJobQueueTest, update_should_move_updating_to_removing_when_out_of_range) {
    std::list<Job> jobs;

    JobQueue queue;
    queue.push(
        jobs.emplace(
            jobs.end(), mAgentBounds, mNavMeshCacheItem, mWorldspace, mChangedTile, ChangeType::update, mProcessTime
        ),
        mNow
    );
    queue.push(
        jobs.emplace(
            jobs.end(), mAgentBounds, mNavMeshCacheItem, mWorldspace, TilePosition(10, 10), ChangeType::update,
            mProcessTime
        ),
        mNow
    );

    ASSERT_EQ(queue.getStats().mUpdating, 2);

    queue.update(TilePosition(10, 10), mMaxTiles, mNow);

    EXPECT_EQ(queue.getStats().mUpdating, 1);
    EXPECT_EQ(queue.getStats().mRemoving, 1);
}

TEST_F(DetourNavigatorJobQueueTest, clear_should_remove_all) {
    const std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now();
    const std::chrono::steady_clock::time_point processTime = now + std::chrono::seconds(1);

    std::list<Job> jobs;
    const auto removing = jobs.emplace(
        jobs.end(), mAgentBounds, mNavMeshCacheItem, mWorldspace, TilePosition(0, 0), ChangeType::remove, mProcessTime
    );
    const auto updating = jobs.emplace(
        jobs.end(), mAgentBounds, mNavMeshCacheItem, mWorldspace, TilePosition(1, 0), ChangeType::update, mProcessTime
    );
    const auto delayed = jobs.emplace(
        jobs.end(), mAgentBounds, mNavMeshCacheItem, mWorldspace, TilePosition(2, 0), ChangeType::update, processTime
    );
    const auto held = jobs.emplace(
        jobs.end(), mAgentBounds, mNavMeshCacheItem, mWorldspace, TilePosition(3, 0), ChangeType::update, mProcessTime
    );

    JobQueue queue;
    queue.push(removing, mNow);
    queue.push(updating, mNow);
    queue.push(delayed, now);
    queue.hold(held);

    ASSERT_EQ(queue.getStats().mRemoving, 1);
    ASSERT_EQ(queue.getStats().mUpdating, 1);
    ASSERT_EQ(queue.getStats().mDelayed, 1);

    queue.clear();

    EXPECT_EQ(queue.getStats().mRemoving, 0);
    EXPECT_EQ(queue.getStats().mUpdating, 0);
    EXPECT_EQ(queue.getStats().mDelayed, 0);
    EXPECT_FALSE(queue.takeHeld({ mNavMeshCacheItem, TilePosition(3, 0) }).has_value());
}
} // namespace
