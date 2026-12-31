#include "navigator.hpp"

#include <algorithm>
#include <cassert>
#include <exception>
#include <utility>

#include <components/contentstore/key.hpp>
#include <components/debug/debuglog.hpp>
#include <components/nav/mesh/navmesh.hpp>
#include <components/nav/store/tilekey.hpp>
#include <components/nav/store/tilestore.hpp>
#include <components/nav/tile/builderror.hpp>
#include <components/nav/tile/buildpolygons.hpp>
#include <components/nav/tile/recastglobalallocator.hpp>
#include <components/nav/tile/settingsutils.hpp>
#include <components/nav/tile/tilebytes.hpp>
#include <components/nav/tile/tilemesh.hpp>
#include <components/nav/tile/voxelfield.hpp>
#include <components/platform/thread.hpp>

namespace Nav {
namespace {
TilePosition getTile(const BuildSettings& settings, const osg::Vec3f& position) {
    return getTilePosition(settings, toNavMeshCoordinates(settings, position));
}

TileRange makeGridRange(const BuildSettings& settings, const CellGridBounds& bounds) {
    const auto getCorner = [&](const std::int32_t offset) {
        const osg::Vec2i cell = bounds.mCenter + osg::Vec2i(offset, offset);
        const auto side = static_cast<float>(bounds.mCellSize);
        const osg::Vec2f corner(static_cast<float>(cell.x()) * side, static_cast<float>(cell.y()) * side);
        return getTilePosition(settings, toNavMeshCoordinates(settings, corner));
    };
    return TileRange{ .mBegin = getCorner(-bounds.mHalfSize), .mEnd = getCorner(bounds.mHalfSize + 1) };
}

constexpr SizeMask getBit(const std::size_t walker) {
    return SizeMask{ 1 } << walker;
}
} // namespace

Navigator::Navigator(const Settings& settings, TileStore* const store, Resource::CacheBudget& budget)
    : mSettings(settings)
    , mReach(TileReach::holdingAtMost(settings.mMaxTilesNumber))
    , mScene(settings.mRecast, settings.mMinUpdateInterval)
    , mStore(store)
    , mCache(budget)
    , mSchedule(
          TileScheduleSettings{
              .mReach = mReach,
              .mRequiredDistance = settings.mWaitUntilMinDistanceToPlayer,
              .mUpdateInterval = settings.mMinUpdateInterval,
          }
      )
    , mArea{ .mReach = mReach } {
    if (!mSettings.mEnabled) {
        return;
    }
    RecastGlobalAllocator::init();
    mThreads.reserve(mSettings.mAsyncNavMeshUpdaterThreads);
    for (std::size_t i = 0; i < mSettings.mAsyncNavMeshUpdaterThreads; ++i) {
        mThreads.push_back(Platform::startThread("navigator", [this] { run(); }));
    }
}

Navigator::~Navigator() {
    const std::scoped_lock lock(mMutex);
    mStops = true;
    mHasWork.notify_all();
}

void Navigator::enter(SceneEdit& edit, const ESM::RefId worldspace, const std::optional<CellGridBounds>& bounds) {
    mBounds = bounds;
    if (worldspace == mWorldspace) {
        return;
    }
    mWorldspace = worldspace;
    edit.clear();

    const std::scoped_lock lock(mMutex);
    mSchedule.clear();
    mArea = TileArea{ .mReach = mReach };
    mLacksTiles = true;
    for (Walker& walker : mWalkers) {
        if (walker.mMesh != nullptr) {
            clearLater(walker.mMesh);
            walker.mMesh = makeMesh();
        }
    }
    mHasWork.notify_all();
}

void Navigator::update(SceneEdit& edit, const osg::Vec3f& player) {
    edit.takeChanged(mChanged);
    if (!mSettings.mEnabled) {
        return;
    }
    const TileArea area = makeArea(player, edit.getRange());

    const std::scoped_lock lock(mMutex);
    for (std::size_t i = 0; i < mWalkers.size(); ++i) {
        if (mWalkers[i].mMesh != nullptr && mWalkers[i].mUsers == 0) {
            dropWalker(i);
        }
    }

    const bool hasMoved = area != mArea;
    if (hasMoved) {
        mArea = area;
        mSchedule.setArea(area);
        for (const Walker& walker : mWalkers) {
            if (walker.mMesh != nullptr) {
                walker.mMesh->setArea(area);
                clearLater(walker.mMesh);
            }
        }
    }

    const TimePoint now = std::chrono::steady_clock::now();
    for (const TileRange& changed : mChanged) {
        postTiles(changed, false, now);
    }
    if (hasMoved || mLacksTiles) {
        postTiles(area.getRange(), true, now);
        mLacksTiles = false;
    }
    mRequiredMost = 0;
    mHasWork.notify_all();
}

bool Navigator::addAgent(const AgentBounds& bounds) {
    if (!mSettings.mEnabled) {
        return true;
    }
    const std::optional<AgentVoxels> size = toVoxels(bounds, mSettings.mRecast);
    if (!size.has_value()) {
        return false;
    }

    const std::scoped_lock lock(mMutex);
    const std::size_t known = findWalker(*size);
    if (known != mWalkers.size()) {
        ++mWalkers[known].mUsers;
        return true;
    }

    // One that no walker is left of may still have its mesh, until the next `update`.
    const auto free = std::ranges::find(mWalkers, 0u, &Walker::mUsers);
    if (free == mWalkers.end()) {
        return false;
    }
    if (free->mMesh != nullptr) {
        dropWalker(static_cast<std::size_t>(free - mWalkers.begin()));
    }
    *free = Walker{ .mBounds = bounds, .mSize = *size, .mUsers = 1, .mMesh = makeMesh() };
    free->mMesh->setArea(mArea);
    mLacksTiles = true;
    return true;
}

void Navigator::removeAgent(const AgentBounds& bounds) {
    const std::optional<AgentVoxels> size = toVoxels(bounds, mSettings.mRecast);
    if (!size.has_value()) {
        return;
    }
    const std::scoped_lock lock(mMutex);
    const std::size_t walker = findWalker(*size);
    if (walker != mWalkers.size() && mWalkers[walker].mUsers > 0) {
        --mWalkers[walker].mUsers;
    }
}

Misc::JobProgress Navigator::awaitRequired(const std::chrono::milliseconds patience) {
    assert(!mScene.isBeingEdited() && "the threads waited for wait for the edit");
    std::unique_lock lock(mMutex);
    std::size_t left = 0;
    const auto isDone = [&] {
        left = mSchedule.expedite();
        return left == 0;
    };
    if (!isDone()) {
        // They may have been waiting for their update interval to pass, with the threads asleep until then.
        mHasWork.notify_all();
        mRequiredMost = std::max(mRequiredMost, left);
        mHasEnded.wait_for(lock, patience, isDone);
    }
    const auto count = static_cast<std::uint32_t>(mRequiredMost);
    return Misc::JobProgress::of(count - static_cast<std::uint32_t>(left), count, left == 0);
}

void Navigator::awaitAll() {
    assert(!mScene.isBeingEdited() && "the threads waited for wait for the edit");
    std::unique_lock lock(mMutex);
    mHasEnded.wait(lock, [&] { return mSchedule.isIdle() && mLeavings.empty() && mClearing == 0; });
}

std::shared_ptr<const NavMesh> Navigator::getNavMesh(const AgentBounds& bounds) const {
    const std::optional<AgentVoxels> size = toVoxels(bounds, mSettings.mRecast);
    if (!size.has_value()) {
        return nullptr;
    }
    const std::scoped_lock lock(mMutex);
    const std::size_t walker = findWalker(*size);
    return walker == mWalkers.size() ? nullptr : mWalkers[walker].mMesh;
}

void Navigator::collectSizes(std::vector<AgentBounds>& sizes) const {
    sizes.clear();
    {
        const std::scoped_lock lock(mMutex);
        for (const Walker& walker : mWalkers) {
            if (walker.mMesh != nullptr) {
                sizes.push_back(walker.mBounds);
            }
        }
    }
    std::ranges::sort(sizes, [](const AgentBounds& lhs, const AgentBounds& rhs) { return lhs < rhs; });
}

float Navigator::getReach() const {
    // The player stands anywhere in the middle tile.
    return static_cast<float>(mReach.getTiles() - 1) * getRealTileSize(mSettings.mRecast);
}

TileRange Navigator::getRange() const {
    const std::scoped_lock lock(mMutex);
    return mArea.getRange();
}

Stats Navigator::getStats() const {
    Stats stats{
        .mScene = mScene.getStats(),
        .mSchedule = {},
        .mCache = mCache.getStats(),
        .mStoreReads = mStoreReads.load(std::memory_order_relaxed),
        .mStoreHits = mStoreHits.load(std::memory_order_relaxed),
        .mStoreWrites = mStoreWrites.load(std::memory_order_relaxed),
    };
    const std::scoped_lock lock(mMutex);
    stats.mSchedule = mSchedule.getStats(std::chrono::steady_clock::now());
    return stats;
}

TileArea Navigator::makeArea(const osg::Vec3f& player, const TileRange& stands) const {
    return TileArea{
        .mCentre = getTile(mSettings.mRecast, player),
        .mReach = mReach,
        .mLoaded = mBounds.has_value() ? getIntersection(stands, makeGridRange(mSettings.mRecast, *mBounds)) : stands,
    };
}

std::size_t Navigator::findWalker(const AgentVoxels& size) const {
    const auto walker = std::ranges::find_if(mWalkers, [&](const Walker& candidate) {
        return candidate.mMesh != nullptr && candidate.mSize == size;
    });
    return static_cast<std::size_t>(walker - mWalkers.begin());
}

std::shared_ptr<NavMesh> Navigator::makeMesh() const {
    return std::make_shared<NavMesh>(mSettings.mRecast, mSettings.mDetour, mSettings.mMaxTilesNumber);
}

SizeMask Navigator::findLacking(const TilePosition& tile, const TileState most) const {
    SizeMask lacking = 0;
    for (std::size_t i = 0; i < mWalkers.size(); ++i) {
        if (mWalkers[i].mMesh != nullptr && mWalkers[i].mMesh->getState(tile) <= most) {
            lacking |= getBit(i);
        }
    }
    return lacking;
}

SizeMask Navigator::getSizes() const {
    SizeMask sizes = 0;
    for (std::size_t i = 0; i < mWalkers.size(); ++i) {
        sizes |= mWalkers[i].mMesh != nullptr ? getBit(i) : 0;
    }
    return sizes;
}

void Navigator::postTiles(const TileRange& tiles, const bool unknownAlone, const TimePoint now) {
    const SizeMask sizes = getSizes();
    const TileRange range = getIntersection(tiles, mArea.getRange());
    for (std::int32_t x = range.mBegin.x(); x < range.mEnd.x(); ++x) {
        for (std::int32_t y = range.mBegin.y(); y < range.mEnd.y(); ++y) {
            const TilePosition tile(x, y);
            if (!mArea.contains(tile)) {
                continue;
            }
            const SizeMask asked = unknownAlone ? findLacking(tile, TileState::Unknown) : sizes;
            if (asked != 0) {
                // One known to be empty that has changed is waited for as well: ground may have come to it.
                mSchedule.post(tile, asked, asked & findLacking(tile, TileState::Empty), now);
            }
        }
    }
}

void Navigator::clearLater(const std::shared_ptr<NavMesh>& mesh) {
    if (std::ranges::find(mLeavings, mesh) == mLeavings.end()) {
        mLeavings.push_back(mesh);
        mHasWork.notify_one();
    }
}

void Navigator::dropWalker(const std::size_t index) {
    mSchedule.forget(getBit(index));
    clearLater(mWalkers[index].mMesh);
    mWalkers[index] = Walker{};
}

// An exception from a job is logged and the job ended. One from ending it, as a queue that could not grow, ends the
// process.
// NOLINTNEXTLINE(bugprone-exception-escape)
void Navigator::run() noexcept {
    Work work;
    std::vector<std::shared_ptr<NavMesh>> leavings;
    std::unique_lock lock(mMutex);
    while (!mStops) {
        if (const std::optional<TileJob> job = mSchedule.take(std::chrono::steady_clock::now())) {
            work.mJob = *job;
            for (std::size_t i = 0; i < mWalkers.size(); ++i) {
                if ((job->mSizes & getBit(i)) != 0) {
                    work.mTargets.push_back({ .mSize = mWalkers[i].mSize, .mMesh = mWalkers[i].mMesh });
                }
            }
            lock.unlock();
            makeTile(work);
            work.mTargets.clear();
            lock.lock();
            mSchedule.finish(*job, findLacking(job->mTile, TileState::Empty));
            mHasEnded.notify_all();
        } else if (!mLeavings.empty()) {
            leavings.swap(mLeavings);
            ++mClearing;
            lock.unlock();
            for (const std::shared_ptr<NavMesh>& mesh : leavings) {
                // Each under a lock of its own, which every query of the mesh waits on.
                while (mesh->removeLeft()) {
                }
            }
            leavings.clear();
            lock.lock();
            --mClearing;
            mHasEnded.notify_all();
        } else if (const std::optional<TimePoint> due = mSchedule.getNextDue()) {
            mHasWork.wait_until(lock, *due);
        } else {
            mHasWork.wait(lock);
        }
    }
}

void Navigator::makeTile(Work& work) {
    const TilePosition& tile = work.mJob.mTile;
    const BuildSettings& settings = mSettings.mRecast;
    const TileGeometry& geometry = work.mGeometry;
    try {
        if (!mScene.gather(tile, work.mGathering, work.mGeometry) || geometry.isEmpty()) {
            for (const Target& target : work.mTargets) {
                target.mMesh->putEmpty(tile);
            }
            return;
        }

        const ContentStore::Key ground = digestGeometry(geometry, settings);
        std::optional<Result<VoxelField, BuildError>> field;
        for (const Target& target : work.mTargets) {
            const ContentStore::Key key = makeTileKey(ground, target.mSize);
            TileMesh mesh;
            if (mCache.get(key, mesh)) {
                makeTile(target, mesh, work);
                continue;
            }

            // **A tile that holds what moved is never kept** (`docs/navigator.md`): its mesh is one moment's.
            const bool isKept = !geometry.mHoldsMoved;
            if (isKept && mStore != nullptr) {
                mStoreReads.fetch_add(1, std::memory_order_relaxed);
                if (const TileMesh* const stored = mStore->read(key, work.mStored); stored != nullptr) {
                    mStoreHits.fetch_add(1, std::memory_order_relaxed);
                    makeTile(target, *stored, work);
                    // The tiles about it came with it, which are asked for next.
                    for (const StoredTile& kept : work.mStored) {
                        mCache.set(kept.mKey, kept.mMesh);
                    }
                    continue;
                }
            }

            if (!field.has_value()) {
                field.emplace(fillVoxels(geometry, settings));
            }
            if (!field->isOk()) {
                warn(tile, target.mSize, nameOf(field->error()));
                target.mMesh->putEmpty(tile);
                continue;
            }
            const Result<TileMesh, BuildError> built
                = buildPolygons(field->value(), geometry.mWater, target.mSize, settings);
            if (!built.isOk()) {
                warn(tile, target.mSize, nameOf(built.error()));
                target.mMesh->putEmpty(tile);
                continue;
            }
            // Ahead of the store, which packs it first: a frame may stand on it.
            makeTile(target, built.value(), work);
            // **A tile with no mesh is a tile** (`docs/navigator.md`, "A navigator tile with no mesh is kept as one").
            if (isKept) {
                mCache.set(key, built.value());
                if (mStore != nullptr) {
                    mStoreWrites.fetch_add(1, std::memory_order_relaxed);
                    mStore->write(key, built.value());
                }
            }
        }
    } catch (const std::exception& e) {
        // What each mesh had of the tile stays, which beats a hole. One that had nothing is told so, or a wait would
        // stand on it for ever.
        Log(Debug::Warning) << "The navigation mesh keeps what it had of tile (" << tile.x() << ", " << tile.y()
                            << "): " << e.what();
        for (const Target& target : work.mTargets) {
            if (target.mMesh->getState(tile) == TileState::Unknown) {
                target.mMesh->putEmpty(tile);
            }
        }
    }
}

void Navigator::makeTile(const Target& target, const TileMesh& mesh, const Work& work) const {
    const TilePosition& tile = work.mJob.mTile;
    if (mesh.isEmpty()) {
        target.mMesh->putEmpty(tile);
        return;
    }
    // Made ahead of the mesh's lock, which every query waits on.
    Result<TileBytes, BuildError> bytes
        = makeTileBytes(mesh, work.mGeometry.mLinks, target.mSize, tile, mSettings.mRecast);
    if (!bytes.isOk()) {
        warn(tile, target.mSize, nameOf(bytes.error()));
        target.mMesh->putEmpty(tile);
        return;
    }
    target.mMesh->put(tile, std::move(bytes.value()));
}

void Navigator::warn(const TilePosition& tile, const AgentVoxels& size, const std::string_view reason) const {
    Log(Debug::Warning) << "The navigation mesh has no tile (" << tile.x() << ", " << tile.y()
                        << ") for a walker of radius " << size.mRadius << " and height " << size.mHeight
                        << " voxels: " << reason;
}
} // namespace Nav
