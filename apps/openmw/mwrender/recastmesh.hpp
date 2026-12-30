#pragma once

#include <cstdint>
#include <map>

#include <osg/ref_ptr>

#include <components/nav/scene/scene.hpp>
#include <components/nav/tile/tilegeometry.hpp>
#include <components/nav/tile/tileposition.hpp>

namespace osg {
class Group;
class Geometry;
class StateSet;
} // namespace osg

namespace Nav {
struct BuildSettings;
struct TileRange;
} // namespace Nav

namespace MWRender {
class RecastMesh {
public:
    RecastMesh(const osg::ref_ptr<osg::Group>& root, bool enabled);
    ~RecastMesh();
    RecastMesh(const RecastMesh&) = delete;
    RecastMesh& operator=(const RecastMesh&) = delete;

    bool toggle();

    /// Shows what stands in `tiles` of `scene`, which the navigator's mesh is built from.
    void update(const Nav::Scene& scene, const Nav::TileRange& tiles, const Nav::BuildSettings& settings);

    void reset();

    void enable();

    void disable();

    bool isEnabled() const { return mEnabled; }

private:
    struct Group {
        /// What stood in the tile as it was drawn (`Nav::Scene::getStamp`).
        std::uint64_t mStamp = 0;

        /// Null where nothing does.
        osg::ref_ptr<osg::Group> mValue;
    };

    osg::ref_ptr<osg::Group> mRootNode;
    bool mEnabled;
    std::map<Nav::TilePosition, Group> mGroups;
    osg::ref_ptr<osg::StateSet> mGroupStateSet;
    osg::ref_ptr<osg::StateSet> mDebugDrawStateSet;
    Nav::Scene::GatherBuffers mGathering;
    Nav::TileGeometry mGeometry;

    void draw(const Nav::Scene& scene, const Nav::TilePosition& tile, const Nav::BuildSettings& settings, Group& group);
};
} // namespace MWRender
