#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <vector>

#include <osg/ref_ptr>

#include <components/nav/tile/tileposition.hpp>
#include <components/settings/navmeshrendermode.hpp>

namespace osg {
class Group;
class Geometry;
class StateSet;
} // namespace osg

namespace Nav {
class NavMesh;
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

    void update(const std::shared_ptr<const Nav::NavMesh>& navMesh, const Nav::Settings& settings);

    void reset();

    void enable();

    void disable();

    bool isEnabled() const { return mEnabled; }

    void setMode(Settings::NavMeshRenderMode value);

private:
    struct Tile {
        /// The mesh's, as the tile was last put.
        std::uint64_t mRevision = 0;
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
    std::weak_ptr<const Nav::NavMesh> mShown;
    std::uint64_t mRevision = 0;
    std::map<Nav::TilePosition, Tile> mTiles;
    std::vector<std::shared_ptr<CreateNavMeshTileGroups>> mWorkItems;
};
} // namespace MWRender
