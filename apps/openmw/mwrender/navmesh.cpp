#include "navmesh.hpp"

#include <algorithm>
#include <cstdint>
#include <functional>
#include <utility>

#include <DetourNavMesh.h>
#include <osg/BlendFunc>
#include <osg/LineWidth>
#include <osg/StateSet>

#include <apps/openmw/mwbase/environment.hpp>
#include <components/nav/debugdraw/detourdebugdraw.hpp>
#include <components/nav/debugdraw/navmeshtilegroup.hpp>
#include <components/nav/mesh/navmesh.hpp>
#include <components/nav/navigator/settings.hpp>
#include <components/resource/resourcesystem.hpp>
#include <components/resource/scenemanager.hpp>
#include <components/sceneutil/depth.hpp>
#include <components/sceneutil/workqueue.hpp>

#include "vismask.hpp"

namespace MWRender {
namespace {
osg::ref_ptr<osg::StateSet> makeDebugDrawStateSet() {
    const osg::ref_ptr<osg::LineWidth> lineWidth = new osg::LineWidth();

    const osg::ref_ptr<osg::BlendFunc> blendFunc = new osg::BlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

    const osg::ref_ptr<SceneUtil::AutoDepth> depth = new SceneUtil::AutoDepth;
    depth->setWriteMask(false);

    osg::ref_ptr<osg::StateSet> stateSet = new osg::StateSet;
    stateSet->setMode(GL_BLEND, osg::StateAttribute::ON);
    stateSet->setRenderingHint(osg::StateSet::TRANSPARENT_BIN);
    stateSet->setAttributeAndModes(lineWidth);
    stateSet->setAttributeAndModes(blendFunc);
    stateSet->setAttributeAndModes(depth);

    return stateSet;
}

/// How often a tile was put, from the least of them at nought to the most at one.
float getHeat(const std::uint32_t puts, const std::uint32_t fewest, const std::uint32_t most) {
    return most == fewest ? 0.5f : static_cast<float>(puts - fewest) / static_cast<float>(most - fewest);
}
} // namespace

struct NavMesh::CreateNavMeshTileGroups final : SceneUtil::WorkItem {
    std::uint64_t mRevision;
    const std::weak_ptr<const Nav::NavMesh> mNavMesh;
    const osg::ref_ptr<osg::StateSet> mGroupStateSet;
    const osg::ref_ptr<osg::StateSet> mDebugDrawStateSet;
    const Nav::Settings mSettings;
    std::map<Nav::TilePosition, Tile> mTiles;
    Settings::NavMeshRenderMode mMode;
    std::atomic_bool mAborted{ false };
    std::mutex mMutex;
    bool mStarted = false;
    std::vector<std::pair<Nav::TilePosition, Tile>> mUpdatedTiles;
    std::vector<Nav::TilePosition> mRemovedTiles;

    explicit CreateNavMeshTileGroups(
        std::uint64_t revision,
        std::weak_ptr<const Nav::NavMesh> navMesh,
        const osg::ref_ptr<osg::StateSet>& groupStateSet,
        const osg::ref_ptr<osg::StateSet>& debugDrawStateSet,
        Nav::Settings settings,
        const std::map<Nav::TilePosition, Tile>& tiles,
        Settings::NavMeshRenderMode mode
    )
        : mRevision(revision)
        , mNavMesh(std::move(navMesh))
        , mGroupStateSet(groupStateSet)
        , mDebugDrawStateSet(debugDrawStateSet)
        , mSettings(settings)
        , mTiles(tiles)
        , mMode(mode) {}

    void doWork() final {
        using Nav::TilePosition;

        const std::scoped_lock lock(mMutex);
        mStarted = true;

        if (mAborted.load(std::memory_order_acquire)) {
            return;
        }

        const auto navMeshPtr = mNavMesh.lock();
        if (navMeshPtr == nullptr) {
            return;
        }

        std::vector<Nav::TilePuts> existingTiles;
        navMeshPtr->collectTiles(existingTiles);

        if (mAborted.load(std::memory_order_acquire)) {
            return;
        }

        std::ranges::sort(existingTiles, std::less(), &Nav::TilePuts::mTile);
        const auto [fewestPuts, mostPuts] = std::ranges::minmax_element(existingTiles, {}, &Nav::TilePuts::mPuts);

        std::vector<Nav::TilePosition> removedTiles;

        for (const auto& [position, tile] : mTiles) {
            if (!std::ranges::binary_search(existingTiles, position, std::less(), &Nav::TilePuts::mTile)) {
                removedTiles.push_back(position);
            }
        }

        std::vector<std::pair<TilePosition, Tile>> updatedTiles;

        const std::uint8_t flags = Nav::NavMeshTileDrawFlagsOffMeshConnections | Nav::NavMeshTileDrawFlagsClosedList
            | (mMode == Settings::NavMeshRenderMode::UpdateFrequency ? Nav::NavMeshTileDrawFlagsHeat : 0);

        for (const Nav::TilePuts& existing : existingTiles) {
            const TilePosition& position = existing.mTile;
            const auto it = mTiles.find(position);
            if (it != mTiles.end() && it->second.mGroup != nullptr && it->second.mRevision == existing.mRevision
                && mMode != Settings::NavMeshRenderMode::UpdateFrequency) {
                continue;
            }

            osg::ref_ptr<osg::Group> group;
            {
                const auto query = navMeshPtr->query();
                const dtNavMesh& navMesh = *query->mWhole.getAttachedNavMesh();
                const dtMeshTile* meshTile = navMesh.getTileAt(position.x(), position.y(), 0);
                if (meshTile == nullptr) {
                    continue;
                }

                if (mAborted.load(std::memory_order_acquire)) {
                    return;
                }

                group = Nav::createNavMeshTileGroup(
                    navMesh, *meshTile, mSettings.mRecast, mSettings.mDetour, mDebugDrawStateSet, flags,
                    getHeat(existing.mPuts, fewestPuts->mPuts, mostPuts->mPuts)
                );
            }
            if (group == nullptr) {
                removedTiles.push_back(position);
                continue;
            }
            group->setNodeMask(Mask_Debug);
            // A tile that changes is drawn by a group of its own.
            group->setDataVariance(osg::Object::STATIC);
            group->setStateSet(mGroupStateSet);
            MWBase::Environment::get().getResourceSystem()->getSceneManager()->recreateShaders(group, "debug");
            updatedTiles.emplace_back(position, Tile{ existing.mRevision, std::move(group) });
        }

        if (mAborted.load(std::memory_order_acquire)) {
            return;
        }

        mUpdatedTiles = std::move(updatedTiles);
        mRemovedTiles = std::move(removedTiles);
    }

    void abort() final { mAborted.store(true, std::memory_order_release); }
};

struct NavMesh::DeallocateCreateNavMeshTileGroups final : SceneUtil::WorkItem {
    std::shared_ptr<NavMesh::CreateNavMeshTileGroups> mWorkItem;

    explicit DeallocateCreateNavMeshTileGroups(std::shared_ptr<NavMesh::CreateNavMeshTileGroups>&& workItem)
        : mWorkItem(std::move(workItem)) {}
};

NavMesh::NavMesh(
    const osg::ref_ptr<osg::Group>& root,
    const std::shared_ptr<SceneUtil::WorkQueue>& workQueue,
    bool enabled,
    Settings::NavMeshRenderMode mode
)
    : mRootNode(root)
    , mWorkQueue(workQueue)
    , mGroupStateSet(Nav::makeDetourGroupStateSet())
    , mDebugDrawStateSet(makeDebugDrawStateSet())
    , mEnabled(enabled)
    , mMode(mode) {}

NavMesh::~NavMesh() {
    if (mEnabled) {
        disable();
    }
    for (const auto& workItem : mWorkItems) {
        workItem->abort();
    }
}

bool NavMesh::toggle() {
    if (mEnabled) {
        disable();
    } else {
        enable();
    }

    return mEnabled;
}

void NavMesh::update(const std::shared_ptr<const Nav::NavMesh>& navMesh, const Nav::Settings& settings) {
    using Nav::TilePosition;

    if (!mEnabled) {
        return;
    }

    {
        std::shared_ptr<CreateNavMeshTileGroups> latestCandidate;
        for (auto it = mWorkItems.begin(); it != mWorkItems.end();) {
            if (!(*it)->isDone()) {
                ++it;
                continue;
            }
            if (latestCandidate == nullptr || latestCandidate->mRevision < (*it)->mRevision) {
                std::swap(latestCandidate, *it);
            }
            if (*it != nullptr) {
                mWorkQueue->addWorkItem(std::make_shared<DeallocateCreateNavMeshTileGroups>(std::move(*it)));
            }
            it = mWorkItems.erase(it);
        }

        if (latestCandidate != nullptr) {
            for (const TilePosition& position : latestCandidate->mRemovedTiles) {
                const auto it = mTiles.find(position);
                if (it == mTiles.end()) {
                    continue;
                }
                mRootNode->removeChild(it->second.mGroup);
                mTiles.erase(it);
            }

            for (auto& [position, tile] : latestCandidate->mUpdatedTiles) {
                const auto it = mTiles.find(position);
                if (it == mTiles.end()) {
                    mRootNode->addChild(tile.mGroup);
                    mTiles.emplace_hint(it, position, std::move(tile));
                } else {
                    mRootNode->replaceChild(it->second.mGroup, tile.mGroup);
                    std::swap(it->second, tile);
                }
            }

            mWorkQueue->addWorkItem(std::make_shared<DeallocateCreateNavMeshTileGroups>(std::move(latestCandidate)));
        }
    }

    const std::uint64_t revision = navMesh->getRevision();

    const bool same = mShown.lock() == navMesh;
    if (!mTiles.empty() && same && mRevision == revision) {
        return;
    }

    if (!same) {
        reset();
        mShown = navMesh;
    }

    mRevision = revision;

    for (auto& workItem : mWorkItems) {
        const std::unique_lock lock(workItem->mMutex, std::try_to_lock);

        if (!lock.owns_lock()) {
            continue;
        }

        if (workItem->mStarted) {
            continue;
        }

        workItem->mRevision = revision;
        workItem->mTiles = mTiles;
        workItem->mMode = mMode;

        return;
    }

    auto workItem = std::make_shared<CreateNavMeshTileGroups>(
        revision, navMesh, mGroupStateSet, mDebugDrawStateSet, settings, mTiles, mMode
    );
    mWorkQueue->addWorkItem(workItem);
    mWorkItems.push_back(std::move(workItem));
}

void NavMesh::reset() {
    for (auto& workItem : mWorkItems) {
        workItem->abort();
    }
    mWorkItems.clear();
    for (auto& [position, tile] : mTiles) {
        mRootNode->removeChild(tile.mGroup);
    }
    mTiles.clear();
}

void NavMesh::enable() {
    mEnabled = true;
}

void NavMesh::disable() {
    reset();
    mEnabled = false;
}

void NavMesh::setMode(Settings::NavMeshRenderMode value) {
    if (mMode == value) {
        return;
    }
    reset();
    mMode = value;
}
} // namespace MWRender
