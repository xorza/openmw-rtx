#include "asyncnavmeshupdater.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <format>
#include <limits>
#include <optional>
#include <type_traits>

#include <boost/geometry.hpp> // IWYU pragma: keep: the strategies the R-tree's queries instantiate
#include <osg/io_utils> // IWYU pragma: keep: the vectors' operator<<, which a log line's template calls

#include <components/debug/debuglog.hpp>
#include <components/loadinglistener/loadinglistener.hpp>
#include <components/misc/thread.hpp>

#include "debug.hpp"
#include "makenavmesh.hpp"
#include "navmeshtilestore.hpp"
#include "settings.hpp"
#include "version.hpp"

namespace DetourNavigator
{
    namespace
    {
        std::int32_t getManhattanDistance(const TilePosition& lhs, const TilePosition& rhs)
        {
            return std::abs(lhs.x() - rhs.x()) + std::abs(lhs.y() - rhs.y());
        }

        /// Whether a wait for `WaitConditionType::requiredTilesPresent` at `playerTile` stands on the job: one of
        /// a tile its mesh lacks nearer the player than `distance` by the sum of the two axes.
        bool isRequired(const Job& job, const TilePosition& playerTile, std::int32_t distance)
        {
            return job.mAbsentTile && getManhattanDistance(playerTile, job.mChangedTile) < distance;
        }

        bool lacksTile(const NavMeshCacheItem& navMesh, const TilePosition& tile)
        {
            return getTile(navMesh.getImpl(), tile) == nullptr;
        }

        MeshTile getMeshTile(const Job& job) noexcept
        {
            return MeshTile{ .mNavMeshCacheItem = job.mNavMeshCacheItem, .mPosition = job.mChangedTile };
        }

        bool isOfAbsentTile(const JobIt job)
        {
            return job->mAbsentTile;
        }

        /// What `JobQueue::mDelayed` is a heap by, which puts the job due the soonest at its front.
        bool isDueLater(const JobIt lhs, const JobIt rhs)
        {
            return lhs->mProcessTime > rhs->mProcessTime;
        }

        std::size_t getNextJobId()
        {
            static std::atomic_size_t nextJobId{ 1 };
            return nextJobId.fetch_add(1);
        }

        std::string makeRevision(const Version& version)
        {
            return std::format(".{}.{}", version.mGeneration, version.mRevision);
        }

        void writeDebugRecastMesh(
            const Settings& settings, const TilePosition& tilePosition, const RecastMesh& recastMesh)
        {
            if (!settings.mEnableWriteRecastMeshToFile)
                return;
            std::string revision;
            if (settings.mEnableRecastMeshFileNameRevision)
                revision = makeRevision(recastMesh.getVersion());
            writeToFile(recastMesh,
                std::format("{}{}.{}.", settings.mRecastMeshPathPrefix, tilePosition.x(), tilePosition.y()), revision,
                settings.mRecast);
        }

        void writeDebugNavMesh(
            const Settings& settings, const GuardedNavMeshCacheItem& navMeshCacheItem, const Version& version)
        {
            if (!settings.mEnableWriteNavMeshToFile)
                return;
            std::string revision;
            if (settings.mEnableNavMeshFileNameRevision)
                revision = makeRevision(version);
            writeToFile(navMeshCacheItem.lockConst()->getImpl(), settings.mNavMeshPathPrefix, revision);
        }
    }

    std::ostream& operator<<(std::ostream& stream, JobStatus value)
    {
        switch (value)
        {
            case JobStatus::Done:
                return stream << "JobStatus::Done";
            case JobStatus::Fail:
                return stream << "JobStatus::Fail";
            case JobStatus::MemoryCacheMiss:
                return stream << "JobStatus::MemoryCacheMiss";
        }
        return stream << "JobStatus::" << static_cast<std::underlying_type_t<JobStatus>>(value);
    }

    Job::Job(const AgentBounds& agentBounds, std::weak_ptr<GuardedNavMeshCacheItem> navMeshCacheItem,
        ESM::RefId worldspace, const TilePosition& changedTile, ChangeType changeType,
        std::chrono::steady_clock::time_point processTime)
        : mId(getNextJobId())
        , mAgentBounds(agentBounds)
        , mNavMeshCacheItem(std::move(navMeshCacheItem))
        , mWorldspace(worldspace)
        , mChangedTile(changedTile)
        , mProcessTime(processTime)
        , mChangeType(changeType)
    {
    }

    void SpatialJobQueue::clear()
    {
        mValues.clear();
        mIndex.clear();
        mAbsentIndex.clear();
        mSize = 0;
    }

    void SpatialJobQueue::push(JobIt job)
    {
        auto it = mValues.find(job->mChangedTile);
        const IndexPoint point(job->mChangedTile.x(), job->mChangedTile.y());

        if (it == mValues.end())
        {
            it = mValues.emplace_hint(it, job->mChangedTile, std::deque<JobIt>());
            mIndex.insert(IndexValue(point, it));
        }

        if (job->mAbsentTile && std::ranges::none_of(it->second, isOfAbsentTile))
            mAbsentIndex.insert(IndexValue(point, it));

        it->second.push_back(job);

        ++mSize;
    }

    JobIt SpatialJobQueue::take(const UpdatingMap::iterator tile, const std::deque<JobIt>::iterator& job)
    {
        std::deque<JobIt>& tileJobs = tile->second;
        assert(job != tileJobs.end() && "a tile indexed for a job it does not hold");
        const JobIt result = *job;
        tileJobs.erase(job);

        --mSize;

        if (tileJobs.empty())
            erase(tile);
        else if (result->mAbsentTile && std::ranges::none_of(tileJobs, isOfAbsentTile))
            mAbsentIndex.remove(IndexValue(IndexPoint(tile->first.x(), tile->first.y()), tile));

        return result;
    }

    SpatialJobQueue::UpdatingMap::iterator SpatialJobQueue::erase(const UpdatingMap::iterator tile)
    {
        const IndexValue indexed(IndexPoint(tile->first.x(), tile->first.y()), tile);
        mIndex.remove(indexed);
        mAbsentIndex.remove(indexed);
        return mValues.erase(tile);
    }

    std::optional<JobIt> SpatialJobQueue::pop(TilePosition playerTile)
    {
        const IndexPoint point(playerTile.x(), playerTile.y());
        const auto it = mIndex.qbegin(boost::geometry::index::nearest(point, 1));

        if (it == mIndex.qend())
            return std::nullopt;

        const auto tile = it->second;
        return take(tile, tile->second.begin());
    }

    std::optional<JobIt> SpatialJobQueue::popAbsentCloserThan(TilePosition playerTile, std::int32_t distance)
    {
        if (distance <= 0)
            return std::nullopt;

        // The square the tiles that near lie in, which keeps the query off every tile queued past it; a distance
        // past what a coordinate holds, as a test's is, reaches every tile.
        const auto coordinate = [&](const std::int32_t player, const std::int64_t sign) {
            return static_cast<std::int32_t>(std::clamp<std::int64_t>(player + sign * (std::int64_t{ distance } - 1),
                std::numeric_limits<std::int32_t>::min(), std::numeric_limits<std::int32_t>::max()));
        };
        const boost::geometry::model::box<IndexPoint> reach(
            IndexPoint(coordinate(playerTile.x(), -1), coordinate(playerTile.y(), -1)),
            IndexPoint(coordinate(playerTile.x(), 1), coordinate(playerTile.y(), 1)));
        const auto it
            = mAbsentIndex.qbegin(boost::geometry::index::nearest(IndexPoint(playerTile.x(), playerTile.y()), 1)
                && boost::geometry::index::intersects(reach)
                && boost::geometry::index::satisfies([&](const IndexValue& value) {
                       return getManhattanDistance(playerTile, value.second->first) < distance;
                   }));

        if (it == mAbsentIndex.qend())
            return std::nullopt;

        const auto tile = it->second;
        return take(tile, std::ranges::find_if(tile->second, isOfAbsentTile));
    }

    void SpatialJobQueue::update(TilePosition playerTile, std::int32_t maxTiles, std::vector<JobIt>& removing)
    {
        for (auto it = mValues.begin(); it != mValues.end();)
        {
            if (shouldAddTile(it->first, playerTile, maxTiles))
            {
                ++it;
                continue;
            }

            for (auto job : it->second)
            {
                job->mChangeType = ChangeType::remove;
                removing.push_back(job);
            }

            mSize -= it->second.size();
            it = erase(it);
        }
    }

    bool JobQueue::hasJob(std::chrono::steady_clock::time_point now) const
    {
        return !mRemoving.empty() || mUpdating.size() > 0
            || (!mDelayed.empty() && mDelayed.front()->mProcessTime <= now);
    }

    void JobQueue::clear()
    {
        mRemoving.clear();
        mDelayed.clear();
        mUpdating.clear();
        mHeld.clear();
    }

    void JobQueue::push(JobIt job, std::chrono::steady_clock::time_point now)
    {
        if (job->mProcessTime > now)
        {
            mDelayed.push_back(job);
            std::ranges::push_heap(mDelayed, isDueLater);
            return;
        }

        if (job->mChangeType == ChangeType::remove)
        {
            mRemoving.push_back(job);
            return;
        }

        mUpdating.push(job);
    }

    std::optional<JobIt> JobQueue::pop(TilePosition playerTile, std::chrono::steady_clock::time_point now)
    {
        if (!mRemoving.empty())
        {
            const JobIt result = mRemoving.back();
            mRemoving.pop_back();
            return result;
        }

        // A delayed job that is due competes with every other update by its distance to the player. Taken only
        // once no other update was queued, a tile near the player changed twice within the update interval
        // waited behind every farther tile, and on a slow machine a new game queues the whole navmesh.
        while (const std::optional<JobIt> due = popDue(now))
            mUpdating.push(*due);

        // **What a wait would stand on goes before every other update, however near** (`docs/architecture.md`,
        // "The navigator's worker serves what a wait stands on first"): a frame waited behind tiles no wait asked
        // for, taken by the straight line where the wait measures by the sum of the axes.
        if (const std::optional<JobIt> job = mUpdating.popAbsentCloserThan(playerTile, mRequiredDistance))
            return job;

        return mUpdating.pop(playerTile);
    }

    void JobQueue::hold(JobIt job)
    {
        [[maybe_unused]] const bool held = mHeld.emplace(getMeshTile(*job), job).second;
        assert(held && "a second job held for one tile");
    }

    std::optional<JobIt> JobQueue::popDue(std::chrono::steady_clock::time_point now)
    {
        if (mDelayed.empty() || mDelayed.front()->mProcessTime > now)
            return std::nullopt;
        std::ranges::pop_heap(mDelayed, isDueLater);
        const JobIt job = mDelayed.back();
        mDelayed.pop_back();
        return job;
    }

    std::optional<JobIt> JobQueue::takeHeld(const MeshTile& tile)
    {
        const auto held = mHeld.find(tile);
        if (held == mHeld.end())
            return std::nullopt;
        const JobIt job = held->second;
        mHeld.erase(held);
        return job;
    }

    bool JobQueue::flush(TilePosition playerTile)
    {
        const auto flushed = std::ranges::partition(
            mDelayed, [&](const JobIt job) { return !isRequired(*job, playerTile, mRequiredDistance); });
        const bool any = !flushed.empty();
        for (const JobIt job : flushed)
        {
            // The reader hands a job back through `push`, which would put it off again.
            job->mProcessTime = {};
            mUpdating.push(job);
        }
        mDelayed.erase(flushed.begin(), flushed.end());
        // A partition promises no order, of what it leaves either.
        std::ranges::make_heap(mDelayed, isDueLater);
        return any;
    }

    void JobQueue::update(TilePosition playerTile, std::int32_t maxTiles, std::chrono::steady_clock::time_point now)
    {
        mUpdating.update(playerTile, maxTiles, mRemoving);

        while (const std::optional<JobIt> due = popDue(now))
        {
            const auto job = *due;

            if (shouldAddTile(job->mChangedTile, playerTile, maxTiles))
            {
                mUpdating.push(job);
            }
            else
            {
                job->mChangeType = ChangeType::remove;
                mRemoving.push_back(job);
            }
        }
    }

    AsyncNavMeshUpdater::AsyncNavMeshUpdater(const Settings& settings, TileCachedRecastMeshManager& recastMeshManager,
        OffMeshConnectionsManager& offMeshConnectionsManager, std::unique_ptr<NavMeshTileStore>&& store,
        Resource::CacheBudget& budget, const Clock& clock)
        : mSettings(settings)
        , mRecastMeshManager(recastMeshManager)
        , mOffMeshConnectionsManager(offMeshConnectionsManager)
        , mClock(clock)
        , mShouldStop()
        , mWaiting(settings.mWaitUntilMinDistanceToPlayer)
        , mNavMeshTilesCache(budget)
        , mStore(std::move(store))
        , mStoreReader(mStore == nullptr ? nullptr : std::make_unique<TileStoreReader>(*this, *mStore))
    {
        for (std::size_t i = 0; i < mSettings.get().mAsyncNavMeshUpdaterThreads; ++i)
            mThreads.emplace_back([&] { process(); });
    }

    // An exception here ends the process, which is what this function means.
    // NOLINTNEXTLINE(bugprone-exception-escape)
    AsyncNavMeshUpdater::~AsyncNavMeshUpdater()
    {
        stop();
    }

    void AsyncNavMeshUpdater::post(const AgentBounds& agentBounds, const SharedNavMeshCacheItem& navMeshCacheItem,
        const TilePosition& playerTile, ESM::RefId worldspace, const std::map<TilePosition, ChangeType>& changedTiles)
    {
        bool playerTileChanged = false;
        {
            auto locked = mPlayerTile.lock();
            playerTileChanged = *locked != playerTile;
            *locked = playerTile;
        }

        if (!playerTileChanged && changedTiles.empty())
            return;

        std::unique_lock lock(mMutex);
        const std::chrono::steady_clock::time_point now = mClock.get().now();

        if (playerTileChanged)
        {
            Log(Debug::Debug) << "Player tile has been changed to " << playerTile;
            mWaiting.update(playerTile, mSettings.get().mMaxTilesNumber, now);
        }

        MeshTile meshTile{ .mNavMeshCacheItem = navMeshCacheItem, .mPosition = {} };

        for (const auto& [changedTile, changeType] : changedTiles)
        {
            meshTile.mPosition = changedTile;
            if (mPushed.insert(meshTile).second)
            {
                const std::chrono::steady_clock::time_point processTime = [&] {
                    if (changeType != ChangeType::update)
                        return std::chrono::steady_clock::time_point();
                    const auto lastUpdate = mLastUpdates.find(meshTile);
                    if (lastUpdate == mLastUpdates.end())
                        return std::chrono::steady_clock::time_point();
                    return lastUpdate->second + mSettings.get().mMinUpdateInterval;
                }();

                const auto it = mJobs.emplace(
                    mJobs.end(), agentBounds, navMeshCacheItem, worldspace, changedTile, changeType, processTime);

                Log(Debug::Debug) << "Post job " << it->mId << " for agent=(" << it->mAgentBounds << ")"
                                  << " changedTile=(" << it->mChangedTile << ")"
                                  << " changeType=" << it->mChangeType;

                // **Held until the job at work on its tile ends** (`removeJob`), and no longer: queued, it was
                // taken while that job stood at the store's reader, found the tile locked and was put off by the
                // update interval, a waiting frame with it. No queued job's tile is at work, then, so none comes
                // into the mesh or leaves it under one.
                if (mProcessingTiles.lockConst()->contains(meshTile))
                    mWaiting.hold(it);
                else
                    queuePostedJob(it, lacksTile(*navMeshCacheItem->lockConst(), changedTile), now);
                ++mPostedCount;
            }
        }

        Log(Debug::Debug) << "Posted " << mJobs.size() << " navigator jobs";

        if (mWaiting.hasJob(now))
            mHasJob.notify_all();

        lock.unlock();

        if (playerTileChanged && mStoreReader != nullptr)
            mStoreReader->update(playerTile);
    }

    void AsyncNavMeshUpdater::wait(WaitConditionType waitConditionType, Loading::Listener* listener)
    {
        switch (waitConditionType)
        {
            case WaitConditionType::requiredTilesPresent:
                waitUntilJobsDoneForNotPresentTiles(listener);
                break;
            case WaitConditionType::allJobsDone:
                waitUntilAllJobsDone();
                break;
        }
    }

    void AsyncNavMeshUpdater::stop()
    {
        mShouldStop = true;
        if (mStoreReader != nullptr)
            mStoreReader->stop();
        std::unique_lock<std::mutex> lock(mMutex);
        mWaiting.clear();
        mHasJob.notify_all();
        lock.unlock();
        for (auto& thread : mThreads)
            if (thread.joinable())
                thread.join();
    }

    void AsyncNavMeshUpdater::waitUntilJobsDoneForNotPresentTiles(Loading::Listener* listener)
    {
        const std::int32_t maxDistanceToPlayer = mSettings.get().mWaitUntilMinDistanceToPlayer;
        if (maxDistanceToPlayer <= 0)
            return;
        const std::size_t initialJobsLeft = getTotalJobs();
        std::size_t maxProgress = initialJobsLeft;
        std::size_t prevJobsLeft = initialJobsLeft;
        std::size_t jobsDone = 0;
        std::size_t jobsLeft = 0;
        const TilePosition playerPosition = *mPlayerTile.lockConst();
        // **A wait takes what it stands on out of its delay** (`docs/architecture.md`, "A wait takes the navigator
        // jobs it stands on out of their delay"): the update interval bounds how often a worker builds a tile
        // again, and held a waiting frame for as long with the worker idle.
        const auto isDone = [&] {
            jobsLeft = mJobs.size();
            if (std::ranges::none_of(
                    mJobs, [&](const Job& job) { return isRequired(job, playerPosition, maxDistanceToPlayer); }))
                return true;
            if (mWaiting.flush(playerPosition))
                mHasJob.notify_all();
            return false;
        };
        std::unique_lock<std::mutex> lock(mMutex);
        if (isDone())
            return;
        // **Woken by the job that ends** (`removeJob`), so the wait is over with its last tile. The tick is the
        // progress bar's, and a wait with no bar to draw has none.
        if (listener == nullptr)
        {
            mDone.wait(lock, isDone);
            return;
        }
        const Loading::ScopedLoad load(listener);
        listener->setLabel("#{OMWEngine:BuildingNavigationMesh}");
        listener->setProgressRange(maxProgress);
        while (!mDone.wait_for(lock, std::chrono::milliseconds(20), isDone))
        {
            if (maxProgress < jobsLeft)
            {
                maxProgress = jobsLeft;
                listener->setProgressRange(maxProgress);
                listener->setProgress(jobsDone);
            }
            else if (jobsLeft < prevJobsLeft)
            {
                const std::size_t newJobsDone = prevJobsLeft - jobsLeft;
                jobsDone += newJobsDone;
                prevJobsLeft = jobsLeft;
                listener->increaseProgress(newJobsDone);
            }
        }
    }

    void AsyncNavMeshUpdater::waitUntilAllJobsDone()
    {
        {
            std::unique_lock<std::mutex> lock(mMutex);
            mDone.wait(lock, [this] { return mJobs.empty(); });
        }
        mProcessingTiles.wait(mProcessed, [](const auto& v) { return v.empty(); });
    }

    AsyncNavMeshUpdaterStats AsyncNavMeshUpdater::getStats() const
    {
        AsyncNavMeshUpdaterStats result;
        {
            const std::scoped_lock lock(mMutex);
            result.mJobs = mJobs.size();
            result.mWaiting = mWaiting.getStats();
            result.mPushed = mPushed.size();
        }
        result.mProcessing = mProcessingTiles.lockConst()->size();
        if (mStoreReader != nullptr)
            result.mStore = mStoreReader->getStats();
        result.mCache = mNavMeshTilesCache.getStats();
        result.mStoreHits = mStoreHits.load(std::memory_order_relaxed);
        result.mStoreWrites = mStoreWrites.load(std::memory_order_relaxed);
        result.mPosted = mPostedCount.load(std::memory_order_relaxed);
        return result;
    }

    // An exception from a job is logged and the job ended. One from ending it, as a queue that could not grow, ends
    // the process.
    // NOLINTNEXTLINE(bugprone-exception-escape)
    void AsyncNavMeshUpdater::process() noexcept
    {
        Log(Debug::Debug) << "Start process navigator jobs by thread=" << std::this_thread::get_id();
        Misc::setCurrentThreadIdlePriority();
        while (!mShouldStop)
        {
            if (auto job = getNextJob(); job != mJobs.end())
            {
                try
                {
                    const JobStatus status = processJob(*job);
                    Log(Debug::Debug) << "Processed job " << job->mId << " with status=" << status
                                      << " changeType=" << job->mChangeType;
                    switch (status)
                    {
                        case JobStatus::Done:
                            unlockTile(*job);
                            // On the store's own thread and queue, which a write is handed to.
                            if (job->mGeneratedNavMeshData != nullptr)
                            {
                                mStore->write(*job->mKey, *job->mGeneratedNavMeshData);
                                mStoreWrites.fetch_add(1, std::memory_order_relaxed);
                            }
                            removeJob(job);
                            break;
                        case JobStatus::Fail:
                            unlockTile(*job);
                            removeJob(job);
                            break;
                        case JobStatus::MemoryCacheMiss:
                        {
                            mStoreReader->enqueueJob(job);
                            break;
                        }
                    }
                }
                catch (const std::exception& e)
                {
                    Log(Debug::Warning) << "Failed to process navmesh job " << job->mId
                                        << " for worldspace=" << job->mWorldspace << " agent=" << job->mAgentBounds
                                        << " changedTile=(" << job->mChangedTile << ")"
                                        << " changeType=" << job->mChangeType
                                        << " by thread=" << std::this_thread::get_id() << ": " << e.what();
                    unlockTile(*job);
                    removeJob(job);
                }
            }
            else
            {
                cleanupLastUpdates();
            }
        }
        Log(Debug::Debug) << "Stop navigator jobs processing by thread=" << std::this_thread::get_id();
    }

    JobStatus AsyncNavMeshUpdater::processJob(Job& job)
    {
        Log(Debug::Debug) << "Processing job " << job.mId << "  for worldspace=" << job.mWorldspace
                          << " agent=" << job.mAgentBounds << ""
                          << " changedTile=(" << job.mChangedTile << ")"
                          << " changeType=" << job.mChangeType << " by thread=" << std::this_thread::get_id();

        const auto navMeshCacheItem = job.mNavMeshCacheItem.lock();

        if (!navMeshCacheItem)
            return JobStatus::Done;

        const auto playerTile = *mPlayerTile.lockConst();

        if (!shouldAddTile(job.mChangedTile, playerTile, mSettings.get().mMaxTilesNumber))
        {
            Log(Debug::Debug) << "Ignore add tile by job " << job.mId << ": too far from player";
            job.mChangeType = ChangeType::remove;
            navMeshCacheItem->lock()->removeTile(job.mChangedTile);
            return JobStatus::Done;
        }

        switch (job.mState)
        {
            case JobState::Initial:
                return processInitialJob(job, *navMeshCacheItem);
            case JobState::WithStoreResult:
                return processJobWithStoreResult(job, *navMeshCacheItem);
        }

        return JobStatus::Done;
    }

    JobStatus AsyncNavMeshUpdater::markAsEmpty(const Job& job, GuardedNavMeshCacheItem& navMeshCacheItem)
    {
        navMeshCacheItem.lock()->markAsEmpty(job.mChangedTile);
        return JobStatus::Done;
    }

    JobStatus AsyncNavMeshUpdater::processInitialJob(Job& job, GuardedNavMeshCacheItem& navMeshCacheItem)
    {
        Log(Debug::Debug) << "Processing initial job " << job.mId;

        std::shared_ptr<RecastMesh> recastMesh = mRecastMeshManager.get().getMesh(job.mWorldspace, job.mChangedTile);

        if (recastMesh == nullptr)
        {
            Log(Debug::Debug) << "Null recast mesh for job " << job.mId;
            return markAsEmpty(job, navMeshCacheItem);
        }

        if (isEmpty(*recastMesh))
        {
            Log(Debug::Debug) << "Empty bounds for job " << job.mId;
            return markAsEmpty(job, navMeshCacheItem);
        }

        try
        {
            writeDebugRecastMesh(mSettings, job.mChangedTile, *recastMesh);
        }
        catch (const std::exception& e)
        {
            Log(Debug::Warning) << "Failed to write debug recast mesh: " << e.what();
        }

        job.mKey = NavMeshTileStore::keyOf(
            mSettings.get().mRecast, job.mAgentBounds, job.mWorldspace, job.mChangedTile, *recastMesh);
        // **A tile that holds what moved is never kept** (`docs/architecture.md`): its mesh is one moment's, so it
        // is neither asked of the store, kept in the cache nor written. Any other is, a tile that changed after it
        // was first made among them: its key is what stands in it, however the job came by it.
        const bool kept = !recastMesh->holdsMoved();
        NavMeshTilesCache::Value cachedNavMeshData = mNavMeshTilesCache.get(*job.mKey);
        std::unique_ptr<PreparedNavMeshData> preparedNavMeshData;
        const PreparedNavMeshData* preparedNavMeshDataPtr = nullptr;

        if (cachedNavMeshData)
        {
            preparedNavMeshDataPtr = &cachedNavMeshData.get();
        }
        else
        {
            if (kept && mStoreReader != nullptr)
            {
                job.mRecastMesh = std::move(recastMesh);
                return JobStatus::MemoryCacheMiss;
            }

            preparedNavMeshData = prepareNavMeshTileData(
                *recastMesh, job.mWorldspace, job.mChangedTile, job.mAgentBounds, mSettings.get().mRecast);

            if (preparedNavMeshData == nullptr)
            {
                Log(Debug::Debug) << "Null navmesh data for job " << job.mId;
                return markAsEmpty(job, navMeshCacheItem);
            }

            if (!kept)
            {
                preparedNavMeshDataPtr = preparedNavMeshData.get();
            }
            else
            {
                cachedNavMeshData = mNavMeshTilesCache.set(*job.mKey, std::move(preparedNavMeshData));
                preparedNavMeshDataPtr = cachedNavMeshData ? &cachedNavMeshData.get() : preparedNavMeshData.get();
            }
        }

        assert(preparedNavMeshDataPtr != nullptr);

        if (isEmpty(*preparedNavMeshDataPtr))
        {
            Log(Debug::Debug) << "No mesh in navmesh data for job " << job.mId;
            return markAsEmpty(job, navMeshCacheItem);
        }

        const auto offMeshConnections = mOffMeshConnectionsManager.get().get(job.mChangedTile);

        const UpdateNavMeshStatus status
            = navMeshCacheItem.lock()->updateTile(job.mChangedTile, std::move(cachedNavMeshData),
                makeNavMeshTileData(*preparedNavMeshDataPtr, offMeshConnections, job.mAgentBounds, job.mChangedTile,
                    mSettings.get().mRecast));

        return handleUpdateNavMeshStatus(status, navMeshCacheItem);
    }

    JobStatus AsyncNavMeshUpdater::processJobWithStoreResult(Job& job, GuardedNavMeshCacheItem& navMeshCacheItem)
    {
        Log(Debug::Debug) << "Processing job with store result " << job.mId;

        std::unique_ptr<PreparedNavMeshData> preparedNavMeshData = std::move(job.mStoredNavMeshData);
        bool generatedNavMeshData = false;

        if (preparedNavMeshData != nullptr)
            mStoreHits.fetch_add(1, std::memory_order_relaxed);

        if (preparedNavMeshData == nullptr)
        {
            preparedNavMeshData = prepareNavMeshTileData(
                *job.mRecastMesh, job.mWorldspace, job.mChangedTile, job.mAgentBounds, mSettings.get().mRecast);
            generatedNavMeshData = true;
        }

        if (preparedNavMeshData == nullptr)
        {
            Log(Debug::Debug) << "Null navmesh data for job " << job.mId;
            return markAsEmpty(job, navMeshCacheItem);
        }

        auto cachedNavMeshData = mNavMeshTilesCache.set(*job.mKey, std::move(preparedNavMeshData));

        const PreparedNavMeshData* preparedNavMeshDataPtr
            = cachedNavMeshData ? &cachedNavMeshData.get() : preparedNavMeshData.get();
        assert(preparedNavMeshDataPtr != nullptr);

        // **A tile with no mesh is a tile** (`docs/architecture.md`, "A navigator tile with no mesh is kept as
        // one"): cached and written as any other, so the next ask reads that there is none where it built to find
        // out.
        const JobStatus result = [&] {
            if (isEmpty(*preparedNavMeshDataPtr))
            {
                Log(Debug::Debug) << "No mesh in navmesh data for job " << job.mId;
                return markAsEmpty(job, navMeshCacheItem);
            }

            const auto offMeshConnections = mOffMeshConnectionsManager.get().get(job.mChangedTile);

            const UpdateNavMeshStatus status
                = navMeshCacheItem.lock()->updateTile(job.mChangedTile, std::move(cachedNavMeshData),
                    makeNavMeshTileData(*preparedNavMeshDataPtr, offMeshConnections, job.mAgentBounds, job.mChangedTile,
                        mSettings.get().mRecast));

            return handleUpdateNavMeshStatus(status, navMeshCacheItem);
        }();

        if (result == JobStatus::Done && generatedNavMeshData)
            job.mGeneratedNavMeshData = std::make_unique<PreparedNavMeshData>(*preparedNavMeshDataPtr);

        return result;
    }

    JobStatus AsyncNavMeshUpdater::handleUpdateNavMeshStatus(
        UpdateNavMeshStatus status, const GuardedNavMeshCacheItem& navMeshCacheItem)
    {
        const Version navMeshVersion = navMeshCacheItem.lockConst()->getVersion();

        try
        {
            writeDebugNavMesh(mSettings, navMeshCacheItem, navMeshVersion);
        }
        catch (const std::exception& e)
        {
            Log(Debug::Warning) << "Failed to write debug navmesh: " << e.what();
        }

        return isSuccess(status) ? JobStatus::Done : JobStatus::Fail;
    }

    // An exception here ends the process, which is what this function means.
    // NOLINTNEXTLINE(bugprone-exception-escape)
    JobIt AsyncNavMeshUpdater::getNextJob() noexcept
    {
        std::unique_lock<std::mutex> lock(mMutex);

        bool shouldStop = false;
        const auto hasJob = [&] {
            shouldStop = mShouldStop.load();
            return shouldStop || mWaiting.hasJob(mClock.get().now());
        };

        if (!mHasJob.wait_for(lock, std::chrono::milliseconds(10), hasJob))
        {
            if (mJobs.empty())
                mDone.notify_all();
            return mJobs.end();
        }

        if (shouldStop)
            return mJobs.end();

        const TilePosition playerTile = *mPlayerTile.lockConst();
        const std::chrono::steady_clock::time_point now = mClock.get().now();

        auto job = mJobs.end();

        if (const std::optional<JobIt> nextJob = mWaiting.pop(playerTile, now))
            job = *nextJob;

        if (job == mJobs.end())
            return job;

        Log(Debug::Debug) << "Pop job " << job->mId << " by thread=" << std::this_thread::get_id();

        if (job->mRecastMesh != nullptr)
            return job;

        [[maybe_unused]] const bool locked = lockTile(*job);
        assert(locked && "a queued job whose tile is at work: one posted while it is is held (`post`)");

        if (job->mChangeType == ChangeType::update)
            mLastUpdates[getMeshTile(*job)] = now;
        mPushed.erase(getMeshTile(*job));

        return job;
    }

    bool AsyncNavMeshUpdater::lockTile(const Job& job)
    {
        Log(Debug::Debug) << "Locking tile by job " << job.mId << " agent=" << job.mAgentBounds << " changedTile=("
                          << job.mChangedTile << ")";
        return mProcessingTiles.lock()->insert(getMeshTile(job)).second;
    }

    void AsyncNavMeshUpdater::unlockTile(const Job& job)
    {
        auto locked = mProcessingTiles.lock();
        locked->erase(getMeshTile(job));
        Log(Debug::Debug) << "Unlocked tile by job " << job.mId << " agent=" << job.mAgentBounds << " changedTile=("
                          << job.mChangedTile << ")";
        if (locked->empty())
            mProcessed.notify_all();
    }

    std::size_t AsyncNavMeshUpdater::getTotalJobs() const
    {
        const std::scoped_lock lock(mMutex);
        return mJobs.size();
    }

    void AsyncNavMeshUpdater::cleanupLastUpdates() noexcept
    {
        const std::chrono::steady_clock::time_point now = mClock.get().now();

        const std::scoped_lock lock(mMutex);

        for (auto it = mLastUpdates.begin(); it != mLastUpdates.end();)
        {
            if (now - it->second > mSettings.get().mMinUpdateInterval)
                it = mLastUpdates.erase(it);
            else
                ++it;
        }
    }

    void AsyncNavMeshUpdater::enqueueJob(JobIt job)
    {
        Log(Debug::Debug) << "Enqueueing job " << job->mId << " by thread=" << std::this_thread::get_id();
        const std::scoped_lock lock(mMutex);
        mWaiting.push(job, mClock.get().now());
        mHasJob.notify_all();
    }

    void AsyncNavMeshUpdater::queuePostedJob(JobIt job, bool absentTile, std::chrono::steady_clock::time_point now)
    {
        job->mAbsentTile = absentTile;
        mWaiting.push(job, now);
    }

    void AsyncNavMeshUpdater::removeJob(JobIt job)
    {
        Log(Debug::Debug) << "Removing job " << job->mId << " by thread=" << std::this_thread::get_id();
        const std::scoped_lock lock(mMutex);
        const MeshTile tile = getMeshTile(*job);
        mJobs.erase(job);
        // The job held for the tile goes on once no job is at work on it: another may have locked it since this
        // one unlocked it, and releases what is held as it ends.
        if (!mProcessingTiles.lockConst()->contains(tile))
        {
            if (const std::optional<JobIt> held = mWaiting.takeHeld(tile))
            {
                // A job whose mesh is gone ends as it is taken, and no wait stands on it.
                const auto navMesh = (*held)->mNavMeshCacheItem.lock();
                queuePostedJob(*held, navMesh != nullptr && lacksTile(*navMesh->lockConst(), (*held)->mChangedTile),
                    mClock.get().now());
                mHasJob.notify_all();
            }
        }
        // Every job ends here with its tile unlocked, which is when a wait's test may have changed.
        mDone.notify_all();
    }

    void TileStoreJobQueue::push(JobIt job)
    {
        const std::scoped_lock lock(mMutex);
        mReading.push(job);
        mHasJob.notify_all();
    }

    std::optional<JobIt> TileStoreJobQueue::pop()
    {
        std::unique_lock lock(mMutex);
        mHasJob.wait(lock, [&] { return mShouldStop || mReading.size() > 0; });
        if (mShouldStop)
            return std::nullopt;
        return mReading.pop(mPlayerTile);
    }

    void TileStoreJobQueue::update(TilePosition playerTile)
    {
        const std::scoped_lock lock(mMutex);
        mPlayerTile = playerTile;
    }

    void TileStoreJobQueue::stop()
    {
        const std::scoped_lock lock(mMutex);
        mReading.clear();
        mShouldStop = true;
        mHasJob.notify_all();
    }

    std::size_t TileStoreJobQueue::size() const
    {
        const std::scoped_lock lock(mMutex);
        return mReading.size();
    }

    TileStoreReader::TileStoreReader(AsyncNavMeshUpdater& updater, NavMeshTileStore& store)
        : mUpdater(updater)
        , mStore(store)
        , mThread([this] { run(); })
    {
    }

    // An exception here ends the process, which is what this function means.
    // NOLINTNEXTLINE(bugprone-exception-escape)
    TileStoreReader::~TileStoreReader()
    {
        stop();
    }

    void TileStoreReader::enqueueJob(JobIt job)
    {
        Log(Debug::Debug) << "Enqueueing store job " << job->mId << " by thread=" << std::this_thread::get_id();
        mQueue.push(job);
    }

    TileStoreStats TileStoreReader::getStats() const
    {
        return TileStoreStats{
            .mReading = mQueue.size(),
            .mReads = mReads.load(std::memory_order_relaxed),
        };
    }

    void TileStoreReader::stop()
    {
        mShouldStop = true;
        mQueue.stop();
        if (mThread.joinable())
            mThread.join();
    }

    // An exception here ends the process, which is what this function means.
    // NOLINTNEXTLINE(bugprone-exception-escape)
    void TileStoreReader::run() noexcept
    {
        while (!mShouldStop)
        {
            if (const std::optional<JobIt> job = mQueue.pop())
            {
                read(**job);
                (*job)->mState = JobState::WithStoreResult;
                mUpdater.enqueueJob(*job);
            }
        }
    }

    void TileStoreReader::read(Job& job)
    {
        mReads.fetch_add(1, std::memory_order_relaxed);
        Log(Debug::Debug) << "Processing store read job " << job.mId;
        job.mStoredNavMeshData = mStore.read(*job.mKey);
    }
}
