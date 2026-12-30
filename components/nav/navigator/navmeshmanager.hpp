#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>

#include <osg/Vec3f>

#include <components/nav/scene/offmeshconnectionsmanager.hpp>
#include <components/nav/scene/recastmeshtiles.hpp>
#include <components/nav/types/agentbounds.hpp>
#include <components/nav/types/cellgridbounds.hpp>
#include <components/nav/types/heightfieldshape.hpp>
#include <components/nav/types/objectplacement.hpp>
#include <components/nav/types/waitconditiontype.hpp>

#include "asyncnavmeshupdater.hpp"

class dtNavMesh;

namespace Nav {
class NavMeshManager {
public:
    NavMeshManager(const Settings& settings, std::unique_ptr<NavMeshTileStore>&& store, Resource::CacheBudget& budget);

    ScopedUpdateGuard makeUpdateGuard() { return mRecastMeshManager.makeUpdateGuard(); }

    void updateBounds(
        ESM::RefId worldspace,
        const std::optional<CellGridBounds>& cellGridBounds,
        const osg::Vec3f& playerPosition,
        const UpdateGuard* guard
    );

    bool addObject(
        const ObjectId id,
        const CollisionShape& shape,
        const btTransform& transform,
        const AreaType areaType,
        ObjectPlacement placement,
        const UpdateGuard* guard
    );

    bool updateObject(ObjectId id, const btTransform& transform, AreaType areaType, const UpdateGuard* guard);

    /// The world has run `elapsed` longer, and what was told elsewhere and has gone the settings'
    /// `mMinUpdateInterval` of its time untold rests where it stands.
    void settle(std::chrono::nanoseconds elapsed, const UpdateGuard* guard);

    void removeObject(const ObjectId id, const UpdateGuard* guard);

    void addAgent(const AgentBounds& agentBounds);

    void addWater(const osg::Vec2i& cellPosition, std::int32_t cellSize, float level, const UpdateGuard* guard);

    void removeWater(const osg::Vec2i& cellPosition, const UpdateGuard* guard);

    void addHeightfield(
        const osg::Vec2i& cellPosition,
        std::int32_t cellSize,
        const HeightfieldShape& shape,
        const UpdateGuard* guard
    );

    void removeHeightfield(const osg::Vec2i& cellPosition, const UpdateGuard* guard);

    bool reset(const AgentBounds& agentBounds);

    void addOffMeshConnection(
        const ObjectId id,
        const osg::Vec3f& start,
        const osg::Vec3f& end,
        const AreaType areaType
    );

    void removeOffMeshConnections(const ObjectId id);

    void update(const osg::Vec3f& playerPosition, const UpdateGuard* guard);

    void wait(WaitConditionType waitConditionType, Loading::Listener* listener);

    SharedNavMeshCacheItem getNavMesh(const AgentBounds& agentBounds) const;

    std::map<AgentBounds, SharedNavMeshCacheItem> getNavMeshes() const;

    Stats getStats() const;

    RecastMeshTiles getRecastMeshTiles() const;

private:
    const Settings& mSettings;
    const std::int32_t mMaxRadius;
    ESM::RefId mWorldspace;
    std::optional<CellGridBounds> mCellGridBounds;
    TileCachedRecastMeshManager mRecastMeshManager;
    OffMeshConnectionsManager mOffMeshConnectionsManager;
    AsyncNavMeshUpdater mAsyncNavMeshUpdater;
    std::map<AgentBounds, SharedNavMeshCacheItem> mCache;
    std::size_t mGenerationCounter = 0;
    std::optional<TilePosition> mPlayerTile;
    std::size_t mLastRecastMeshManagerRevision = 0;
    /// The time the world has run, which a rest is measured in: no wall clock, so a pause or a slow frame
    /// is no rest.
    std::chrono::nanoseconds mWorldTime{ 0 };

    inline SharedNavMeshCacheItem getCached(const AgentBounds& agentBounds) const;

    inline void update(
        const AgentBounds& agentBounds,
        const TilePosition& playerTile,
        const TilesPositionsRange& range,
        const SharedNavMeshCacheItem& cached,
        const std::map<osg::Vec2i, ChangeType>& changedTiles
    );
};
} // namespace Nav
