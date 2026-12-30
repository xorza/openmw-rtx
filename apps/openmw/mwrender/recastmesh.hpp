#pragma once

#include <osg/ref_ptr>

#include <components/nav/navigator/version.hpp>
#include <components/nav/scene/recastmeshtiles.hpp>

namespace osg {
class Group;
class Geometry;
class StateSet;
} // namespace osg

namespace Nav {
struct Settings;
}

namespace MWRender {
class RecastMesh {
public:
    RecastMesh(const osg::ref_ptr<osg::Group>& root, bool enabled);
    ~RecastMesh();
    RecastMesh(const RecastMesh&) = delete;
    RecastMesh& operator=(const RecastMesh&) = delete;

    bool toggle();

    void update(const Nav::RecastMeshTiles& recastMeshTiles, const Nav::Settings& settings);

    void reset();

    void enable();

    void disable();

    bool isEnabled() const { return mEnabled; }

private:
    struct Group {
        Nav::Version mVersion;
        osg::ref_ptr<osg::Group> mValue;
    };

    osg::ref_ptr<osg::Group> mRootNode;
    bool mEnabled;
    std::map<Nav::TilePosition, Group> mGroups;
    osg::ref_ptr<osg::StateSet> mGroupStateSet;
    osg::ref_ptr<osg::StateSet> mDebugDrawStateSet;
};
} // namespace MWRender
