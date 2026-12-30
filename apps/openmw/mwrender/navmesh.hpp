#pragma once

#include <cstddef>
#include <map>
#include <memory>
#include <vector>

#include <osg/ref_ptr>

#include <components/misc/guarded.hpp>
#include <components/nav/navigator/version.hpp>
#include <components/nav/tile/tileposition.hpp>
#include <components/settings/navmeshrendermode.hpp>

class dtNavMesh;

namespace osg {
class Group;
class Geometry;
class StateSet;
} // namespace osg

namespace Nav {
class NavMeshCacheItem;
struct Settings;
} // namespace Nav

namespace SceneUtil {
class WorkQueue;
}

namespace MWRender {
class NavMesh {
public:
    explicit NavMesh(
        const osg::ref_ptr<osg::Group>& root,
        const std::shared_ptr<SceneUtil::WorkQueue>& workQueue,
        bool enabled,
        Settings::NavMeshRenderMode mode
    );
    ~NavMesh();
    NavMesh(const NavMesh&) = delete;
    NavMesh& operator=(const NavMesh&) = delete;

    bool toggle();

    void update(
        const std::shared_ptr<Misc::ScopeGuarded<Nav::NavMeshCacheItem>>& navMesh,
        const Nav::Settings& settings
    );

    void reset();

    void enable();

    void disable();

    bool isEnabled() const { return mEnabled; }

    void setMode(Settings::NavMeshRenderMode value);

private:
    struct Tile {
        Nav::Version mVersion;
        osg::ref_ptr<osg::Group> mGroup;
    };

    struct CreateNavMeshTileGroups;
    struct DeallocateCreateNavMeshTileGroups;

    osg::ref_ptr<osg::Group> mRootNode;
    std::shared_ptr<SceneUtil::WorkQueue> mWorkQueue;
    osg::ref_ptr<osg::StateSet> mGroupStateSet;
    osg::ref_ptr<osg::StateSet> mDebugDrawStateSet;
    bool mEnabled;
    Settings::NavMeshRenderMode mMode;

    /// The mesh drawn, which another size's differs from however the sizes are counted.
    std::weak_ptr<Misc::ScopeGuarded<Nav::NavMeshCacheItem>> mShown;
    Nav::Version mVersion;
    std::map<Nav::TilePosition, Tile> mTiles;
    std::vector<std::shared_ptr<CreateNavMeshTileGroups>> mWorkItems;
};
} // namespace MWRender
