#pragma once

#include <osg/ref_ptr>

namespace osg {
class Group;
class StateSet;
} // namespace osg

namespace Nav {
class RecastMesh;
struct BuildSettings;
} // namespace Nav

namespace SceneUtil {
osg::ref_ptr<osg::Group> createRecastMeshGroup(
    const Nav::RecastMesh& recastMesh,
    const Nav::BuildSettings& settings,
    const osg::ref_ptr<osg::StateSet>& debugDrawStateSet
);
}
