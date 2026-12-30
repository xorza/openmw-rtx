#pragma once

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <iosfwd>
#include <list>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <thread>
#include <vector>

#include <boost/geometry/geometries/point.hpp>
#include <boost/geometry/index/rtree.hpp>

#include <components/contentstore/key.hpp>
#include <components/nav/mesh/guardednavmeshcacheitem.hpp>
#include <components/nav/mesh/navmeshcacheitem.hpp>
#include <components/nav/mesh/sharednavmeshcacheitem.hpp>
#include <components/nav/scene/changetype.hpp>
#include <components/nav/scene/offmeshconnectionsmanager.hpp>
#include <components/nav/scene/tilecachedrecastmeshmanager.hpp>
#include <components/nav/store/navmeshtilescache.hpp>
#include <components/nav/store/navmeshtilestore.hpp>
#include <components/nav/tile/agentvoxels.hpp>
#include <components/nav/tile/tilegeometry.hpp>
#include <components/nav/tile/tilemesh.hpp>
#include <components/nav/tile/tileposition.hpp>
#include <components/nav/types/agentbounds.hpp>
#include <components/nav/types/waitconditiontype.hpp>

#include "clock.hpp"
#include "stats.hpp"

class dtNavMesh;

namespace Loading {
class Listener;
}

namespace Nav {
enum class JobState {
    Initial,
    WithStoreResult,
};

struct Job {
    const std::size_t mId;
    const AgentBounds mAgentBounds;
    const std::weak_ptr<GuardedNavMeshCacheItem> mNavMeshCacheItem;
    const ESM::RefId mWorldspace;
    const TilePosition mChangedTile;
    std::chrono::steady_clock::time_point mProcessTime;
    ChangeType mChangeType;
    JobState mState = JobState::Initial;
    TileGeometry mGeometry;

    /// Whether the job's mesh lacked its tile when the job was queued, which holds until the job ends: a tile
    /// comes into a mesh and leaves it only in a job of its own, and a job posted while one is at work is held
    /// until that one ends (`JobQueue::hold`). **The mesh is asked, and nothing beside it keeps count of its
    /// tiles** (`docs/navigator.md`).
    bool mAbsentTile = false;

    /// The key the cache keeps the tile under and the store files it under, once the job gathered its ground
    /// (`processInitialJob`): nothing before.
    std::optional<ContentStore::Key> mKey;
    std::optional<TileMesh> mStoredMesh;
    std::optional<TileMesh> mBuiltMesh;

    Job(const AgentBounds& agentBounds,
        std::weak_ptr<GuardedNavMeshCacheItem> navMeshCacheItem,
        ESM::RefId worldspace,
        const TilePosition& changedTile,
        ChangeType changeType,
        std::chrono::steady_clock::time_point processTime);
};

using JobIt = std::list<Job>::iterator;

/// A tile of a mesh, which is what a job is of: one job at the most is queued for it and one at work on it.
/// **Told by the mesh, and not by the agent the mesh is of** (`docs/navigator.md`, "A navigator job is of a
/// mesh's tile"): an agent is given a new mesh at a change of worldspace and when its last actor left and
/// another came, and a job of the mesh before is no job of the new one's. The pointer is compared by owner
/// and held, so a mesh that is gone is told from every mesh made after it.
struct MeshTile {
    std::weak_ptr<GuardedNavMeshCacheItem> mNavMeshCacheItem;
    TilePosition mPosition;

    friend bool operator<(const MeshTile& lhs, const MeshTile& rhs) noexcept {
        if (lhs.mNavMeshCacheItem.owner_before(rhs.mNavMeshCacheItem)) {
            return true;
        }
        if (rhs.mNavMeshCacheItem.owner_before(lhs.mNavMeshCacheItem)) {
            return false;
        }
        return lhs.mPosition < rhs.mPosition;
    }
};

class SpatialJobQueue {
public:
    std::size_t size() const { return mSize; }

    void clear();

    void push(JobIt job);

    std::optional<JobIt> pop(TilePosition playerTile);

    /// The job of a tile the mesh lacks (`Job::mAbsentTile`) nearer the player than `distance` by the sum of
    /// the two axes, the nearest by the straight line of those queued, where there is one: what a wait for
    /// `WaitConditionType::requiredTilesPresent` stands on.
    std::optional<JobIt> popAbsentCloserThan(TilePosition playerTile, std::int32_t distance);

    void update(TilePosition playerTile, std::int32_t maxTiles, std::vector<JobIt>& removing);

private:
    using IndexPoint = boost::geometry::model::point<std::int32_t, 2, boost::geometry::cs::cartesian>;
    using UpdatingMap = std::map<TilePosition, std::deque<JobIt>>;
    using IndexValue = std::pair<IndexPoint, UpdatingMap::iterator>;
    using Index = boost::geometry::index::rtree<IndexValue, boost::geometry::index::linear<4>>;

    std::size_t mSize = 0;
    UpdatingMap mValues;
    Index mIndex;
    /// The tiles of `mIndex` with a job of a tile the mesh lacks among theirs, so that asking for one walks
    /// no job of any other.
    Index mAbsentIndex;

    JobIt take(UpdatingMap::iterator tile, const std::deque<JobIt>::iterator& job);

    /// Takes the tile out of the map and of both indexes, answering the tile after it.
    UpdatingMap::iterator erase(UpdatingMap::iterator tile);
};

class JobQueue {
public:
    JobQueue() = default;

    /// @param requiredDistance `wait until min distance to player`: the jobs of tiles the mesh lacks nearer
    /// the player than this are taken before every other update. Nought, as by default, puts none first.
    explicit JobQueue(std::int32_t requiredDistance)
        : mRequiredDistance(requiredDistance) {}

    JobQueueStats getStats() const {
        return JobQueueStats{
            .mRemoving = mRemoving.size(),
            .mUpdating = mUpdating.size(),
            .mDelayed = mDelayed.size(),
        };
    }

    bool hasJob(std::chrono::steady_clock::time_point now) const;

    void clear();

    void push(JobIt job, std::chrono::steady_clock::time_point now);

    std::optional<JobIt> pop(TilePosition playerTile, std::chrono::steady_clock::time_point now);

    void update(TilePosition playerTile, std::int32_t maxTiles, std::chrono::steady_clock::time_point now);

    /// Keeps `job`, posted while a job of its tile is at work, out of the queue until that one ends. One a
    /// tile at the most: a tile is posted again only once its queued job was taken.
    void hold(JobIt job);

    /// The job held for `tile`, taken out, where there is one.
    std::optional<JobIt> takeHeld(const MeshTile& tile);

    /// Takes the delayed jobs a wait at `playerTile` stands on out of their delay, as the kernel's
    /// `flush_delayed_work` does for its waiter, and says whether there was one.
    bool flush(TilePosition playerTile);

private:
    std::int32_t mRequiredDistance = 0;
    std::vector<JobIt> mRemoving;
    SpatialJobQueue mUpdating;
    /// A heap by `Job::mProcessTime` with the job due the soonest first (`docs/navigator.md`, "The
    /// navigator's delayed jobs are a heap by the time each is due"): a job's time is its tile's last update's
    /// and not the post's, so in the order they were posted a job due sooner waited behind one due later.
    std::vector<JobIt> mDelayed;
    std::map<MeshTile, JobIt> mHeld;

    /// The delayed job due the soonest, taken out, where it is due.
    std::optional<JobIt> popDue(std::chrono::steady_clock::time_point now);
};

enum class JobStatus {
    Done,
    Fail,
    MemoryCacheMiss,
};

std::ostream& operator<<(std::ostream& stream, JobStatus value);

/// The jobs the store's reader is handed, nearest the player first.
class TileStoreJobQueue {
public:
    void push(JobIt job);

    std::optional<JobIt> pop();

    void update(TilePosition playerTile);

    void stop();

    std::size_t size() const;

private:
    mutable std::mutex mMutex;
    std::condition_variable mHasJob;
    SpatialJobQueue mReading;
    TilePosition mPlayerTile;
    bool mShouldStop = false;
};

class AsyncNavMeshUpdater;

/// Reads a job's tile from the store on a thread of its own, off the updater's, which a read would wait
/// on the disk on, and hands the job back with what it found.
class TileStoreReader {
public:
    TileStoreReader(AsyncNavMeshUpdater& updater, NavMeshTileStore& store);

    ~TileStoreReader();

    TileStoreStats getStats() const;

    void enqueueJob(JobIt job);

    void update(TilePosition playerTile) { mQueue.update(playerTile); }

    void stop();

private:
    AsyncNavMeshUpdater& mUpdater;
    NavMeshTileStore& mStore;
    TileStoreJobQueue mQueue;
    std::atomic_bool mShouldStop{ false };
    std::atomic_size_t mReads{ 0 };
    std::thread mThread;

    inline void run() noexcept;

    inline void read(Job& job);
};

class AsyncNavMeshUpdater {
public:
    /// @param clock what a job's delay is timed by, which outlives the updater.
    AsyncNavMeshUpdater(
        const Settings& settings,
        TileCachedRecastMeshManager& recastMeshManager,
        OffMeshConnectionsManager& offMeshConnectionsManager,
        std::unique_ptr<NavMeshTileStore>&& store,
        Resource::CacheBudget& budget,
        const Clock& clock = steadyClock()
    );
    ~AsyncNavMeshUpdater();

    void post(
        const AgentBounds& agentBounds,
        const SharedNavMeshCacheItem& navMeshCacheItem,
        const TilePosition& playerTile,
        ESM::RefId worldspace,
        const std::map<TilePosition, ChangeType>& changedTiles
    );

    void wait(WaitConditionType waitConditionType, Loading::Listener* listener);

    void stop();

    AsyncNavMeshUpdaterStats getStats() const;

    void enqueueJob(JobIt job);

    void removeJob(JobIt job);

private:
    std::reference_wrapper<const Settings> mSettings;
    std::reference_wrapper<TileCachedRecastMeshManager> mRecastMeshManager;
    std::reference_wrapper<OffMeshConnectionsManager> mOffMeshConnectionsManager;
    std::reference_wrapper<const Clock> mClock;
    std::atomic_bool mShouldStop;
    mutable std::mutex mMutex;
    std::condition_variable mHasJob;
    std::condition_variable mDone;
    std::condition_variable mProcessed;
    std::list<Job> mJobs;
    JobQueue mWaiting;
    std::set<MeshTile> mPushed;
    Misc::ScopeGuarded<TilePosition> mPlayerTile;
    NavMeshTilesCache mNavMeshTilesCache;
    Misc::ScopeGuarded<std::set<MeshTile>> mProcessingTiles;
    std::map<MeshTile, std::chrono::steady_clock::time_point> mLastUpdates;
    std::vector<std::thread> mThreads;
    /// Before its reader, which reads it until it stops.
    std::unique_ptr<NavMeshTileStore> mStore;
    std::unique_ptr<TileStoreReader> mStoreReader;
    std::atomic_size_t mStoreHits{ 0 };
    std::atomic_size_t mStoreWrites{ 0 };
    std::atomic_size_t mPostedCount{ 0 };

    void process() noexcept;

    JobStatus processJob(Job& job);

    inline JobStatus markAsEmpty(const Job& job, GuardedNavMeshCacheItem& navMeshCacheItem);

    inline JobStatus processInitialJob(Job& job, GuardedNavMeshCacheItem& navMeshCacheItem);

    inline JobStatus processJobWithStoreResult(Job& job, GuardedNavMeshCacheItem& navMeshCacheItem);

    /// The polygons of the job's size on `geometry`, or nothing where the build failed.
    std::optional<TileMesh> buildMesh(const Job& job, const TileGeometry& geometry) const;

    AgentVoxels getSize(const Job& job) const;

    /// Puts a tile the cache keeps into the job's mesh.
    JobStatus putKeptTile(const Job& job, NavMeshTilesCache::Value&& kept, GuardedNavMeshCacheItem& navMeshCacheItem);

    /// Puts the tile made of `mesh` into the job's mesh, which holds `kept` for as long as it holds the tile.
    inline JobStatus putTile(
        const Job& job,
        const TileMesh& mesh,
        NavMeshTilesCache::Value&& kept,
        GuardedNavMeshCacheItem& navMeshCacheItem
    );

    inline JobIt getNextJob() noexcept;

    void postThreadJob(JobIt job, std::deque<JobIt>& queue);

    /// Queues a job as it is posted, or as the job its tile was at work in ends, with whether its mesh lacks
    /// its tile (`Job::mAbsentTile`).
    inline void queuePostedJob(JobIt job, bool absentTile, std::chrono::steady_clock::time_point now);

    bool lockTile(const Job& job);

    void unlockTile(const Job& job);

    inline void cleanupLastUpdates() noexcept;

    inline void waitUntilJobsDoneForNotPresentTiles(Loading::Listener* listener);

    inline void waitUntilAllJobsDone();
};
} // namespace Nav
