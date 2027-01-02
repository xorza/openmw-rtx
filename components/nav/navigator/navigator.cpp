#include "navigator.hpp"

#include <algorithm>
#include <cassert>
#include <exception>
#include <utility>

#include <glm/vec2.hpp>

#include <components/common/vitals/deed.hpp>
#include <components/common/vitals/threadvitals.hpp>
#include <components/contentstore/key.hpp>
#include <components/debug/debuglog.hpp>
#include <components/nav/graph/graphtile.hpp>
#include <components/nav/mesh/navmesh.hpp>
#include <components/nav/store/tilekey.hpp>
#include <components/nav/tile/builderror.hpp>
#include <components/nav/tile/makegraphtile.hpp>
#include <components/nav/tile/settingsutils.hpp>
#include <components/nav/tile/tilebuilder.hpp>
#include <components/nav/tile/tilemesh.hpp>
#include <components/nav/tile/voxelfield.hpp>
#include <components/threads/threadsystem.hpp>
#include <components/vitals/board.hpp>
#include <components/vitals/limit.hpp>

namespace Nav {
namespace {
TilePosition getTile(const BuildSettings& settings, const osg::Vec3f& position) {
    return getTilePosition(settings, toNavMeshCoordinates(settings, position));
}

TileRange makeGridRange(const BuildSettings& settings, const CellGridBounds& bounds) {
    const auto getCorner = [&](const std::int32_t offset) {
        const osg::Vec2i cell = bounds.mCenter + osg::Vec2i(offset, offset);
        const auto side = static_cast<float>(bounds.mCellSize);
        const glm::vec2 corner(static_cast<float>(cell.x()) * side, static_cast<float>(cell.y()) * side);
        return getTilePosition(settings, toNavMeshCoordinates(settings, corner));
    };
    return TileRange{ .mBegin = getCorner(-bounds.mHalfSize), .mEnd = getCorner(bounds.mHalfSize + 1) };
}

constexpr SizeMask getBit(const std::size_t walker) {
    return SizeMask{ 1 } << walker;
}
} // namespace

Navigator::Navigator(
    Threads::ThreadSystem& threads,
    Vitals::Board& board,
    const Settings& settings,
    TileStore* const store,
    Resource::CacheBudget& budget,
    PlaceIndex places
)
    : mSettings(settings)
    , mReach(TileReach::holdingAtMost(settings.mMaxTilesNumber))
    , mScene(settings.mRecast, settings.mMinUpdateInterval)
    , mTiles(store, budget, std::move(places))
    , mSchedule(
          TileScheduleSettings{
              .mReach = mReach,
              .mRequiredDistance = settings.mWaitUntilMinDistanceToPlayer,
              .mUpdateInterval = settings.mMinUpdateInterval,
          }
      )
    , mLateFigure(board.addFigure("navigation tiles late", Vitals::Unit::Number, Vitals::Kind::Level))
    , mArea{ .mReach = mReach } {
    board.addLimit(
        {
            .mFigure = mLateFigure,
            .mSide = Vitals::Limit::Side::Over,
            .mBound = 0.0,
            .mFor = std::chrono::seconds(5),
            .mFlag = &sPathsLate,
        }
    );
    if (!mSettings.mEnabled) {
        return;
    }
    mThreads.reserve(mSettings.mAsyncNavMeshUpdaterThreads);
    for (std::size_t i = 0; i < mSettings.mAsyncNavMeshUpdaterThreads; ++i) {
        mThreads.push_back(threads.start("navigator", Threads::Priority::Normal, [this] { run(); }));
    }
}

Navigator::~Navigator() {
    const std::scoped_lock lock(mMutex);
    mStops = true;
    mHasWork.notifyAll();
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
    mHasWork.notifyAll();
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

    for (const TileRange& changed : mChanged) {
        postTiles(changed, false);
    }
    if (hasMoved || mLacksTiles) {
        postTiles(area.getRange(), true);
        mLacksTiles = false;
    }
    mRequiredMost = 0;
    mLateFigure.set(static_cast<double>(mSchedule.countRequired()));
    mHasWork.notifyAll();
}

bool Navigator::setWalker(const ObjectId actor, const AgentBounds& bounds) {
    if (!mSettings.mEnabled) {
        return true;
    }
    const std::optional<AgentVoxels> size = toVoxels(bounds, mSettings.mRecast);

    const std::scoped_lock lock(mMutex);
    if (const auto known = mActors.find(actor); known != mActors.end()) {
        Walker& before = mWalkers[known->second];
        if (before.mSize == size) {
            return true;
        }
        --before.mUsers;
        mActors.erase(known);
    }
    if (!size.has_value()) {
        return false;
    }

    std::size_t walker = findWalker(*size);
    if (walker == mWalkers.size()) {
        // One that no walker is left of may still have its mesh, until the next `update`.
        const auto free = std::ranges::find(mWalkers, 0u, &Walker::mUsers);
        if (free == mWalkers.end()) {
            return false;
        }
        walker = static_cast<std::size_t>(free - mWalkers.begin());
        if (free->mMesh != nullptr) {
            dropWalker(walker);
        }
        *free = Walker{ .mBounds = bounds, .mSize = *size, .mMesh = makeMesh() };
        free->mMesh->setArea(mArea);
        mLacksTiles = true;
    }
    ++mWalkers[walker].mUsers;
    mActors.emplace(actor, walker);
    return true;
}

void Navigator::removeWalker(const ObjectId actor) {
    const std::scoped_lock lock(mMutex);
    if (const auto known = mActors.find(actor); known != mActors.end()) {
        --mWalkers[known->second].mUsers;
        mActors.erase(known);
    }
}

Threads::JobProgress Navigator::awaitRequired(const std::chrono::milliseconds patience) {
    assert(!mScene.isBeingEdited() && "the threads waited for wait for the edit");
    std::unique_lock lock(mMutex);
    std::size_t left = 0;
    const auto isDone = [&] {
        left = mSchedule.countRequired();
        return left == 0;
    };
    if (!isDone()) {
        mRequiredMost = std::max(mRequiredMost, left);
        mHasEnded.waitUntil(lock, std::chrono::steady_clock::now() + patience, isDone);
    }
    const auto count = static_cast<std::uint32_t>(mRequiredMost);
    return Threads::JobProgress::of(count - static_cast<std::uint32_t>(left), count, left == 0);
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
        .mTiles = mTiles.getStats(),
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
    return std::make_shared<NavMesh>(mSettings.mRecast, mSettings.mMaxTilesNumber);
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

void Navigator::postTiles(const TileRange& tiles, const bool unknownAlone) {
    const SizeMask sizes = getSizes();
    const TileRange range = getIntersection(tiles, mArea.getRange());
    const TimePoint now = std::chrono::steady_clock::now();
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
        mHasWork.notifyOne();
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
            Common::noteTaken("tiles", job->mAsked);
            {
                const Common::WorkScope worked(Common::Doing::Turn, "tile");
                makeTile(work);
            }
            work.mTargets.clear();
            lock.lock();
            mSchedule.finish(*job, findLacking(job->mTile, TileState::Empty));
            mLateFigure.set(static_cast<double>(mSchedule.countRequired()));
            mHasEnded.notifyAll();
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
            mHasEnded.notifyAll();
        } else {
            mHasWork.waitForAny(lock, mSchedule.getNextDue());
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
        TileBuilder builder(settings);
        std::optional<Result<VoxelField, BuildError>> field;
        for (const Target& target : work.mTargets) {
            const ContentStore::Key key = makeTileKey(ground, target.mSize);
            // **A tile that holds what moved is never kept** (`docs/navigator.md`): its mesh is one moment's.
            const bool isKept = !geometry.mHoldsMoved;
            if (isKept) {
                if (const std::shared_ptr<const TileBlock> mesh = mTiles.find(key)) {
                    makeTile(target, *mesh, work);
                    continue;
                }
            }

            if (!field.has_value()) {
                field.emplace(builder.fillVoxels(geometry));
            }
            if (!field->isOk()) {
                warn(tile, target.mSize, nameOf(field->error()));
                target.mMesh->putEmpty(tile);
                continue;
            }
            Result<TileMesh, BuildError> built = builder.buildPolygons(field->value(), geometry.mWater, target.mSize);
            if (!built.isOk()) {
                warn(tile, target.mSize, nameOf(built.error()));
                target.mMesh->putEmpty(tile);
                continue;
            }
            // Ahead of the store, which packs it first: a frame may stand on it.
            makeTile(target, TileBlock(built.value()), work);
            // **A tile with no mesh is a tile** (`docs/navigator.md`, "A navigator tile with no mesh is kept as one").
            if (isKept) {
                mTiles.keep(key, std::move(built.value()));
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

void Navigator::makeTile(const Target& target, const TileBlock mesh, const Work& work) const {
    const TilePosition& tile = work.mJob.mTile;
    if (mesh.isEmpty()) {
        target.mMesh->putEmpty(tile);
        return;
    }
    // Made ahead of the mesh's lock, which every query waits on.
    Result<GraphTile, BuildError> made = makeGraphTile(mesh, work.mGeometry, target.mSize, tile, mSettings.mRecast);
    if (!made.isOk()) {
        warn(tile, target.mSize, nameOf(made.error()));
        target.mMesh->putEmpty(tile);
        return;
    }
    target.mMesh->put(std::move(made.value()));
}

void Navigator::warn(const TilePosition& tile, const AgentVoxels& size, const std::string_view reason) const {
    Log(Debug::Warning) << "The navigation mesh has no tile (" << tile.x() << ", " << tile.y()
                        << ") for a walker of radius " << size.mRadius << " and height " << size.mHeight
                        << " voxels: " << reason;
}
} // namespace Nav
