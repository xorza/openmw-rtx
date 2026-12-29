#pragma once

#include <osg/ref_ptr>

namespace osg
{
class Group;
class StateSet;
} // namespace osg

namespace DetourNavigator
{
class RecastMesh;
struct RecastSettings;
} // namespace DetourNavigator

namespace SceneUtil
{
osg::ref_ptr<osg::Group> createRecastMeshGroup(
    const DetourNavigator::RecastMesh& recastMesh,
    const DetourNavigator::RecastSettings& settings,
    const osg::ref_ptr<osg::StateSet>& debugDrawStateSet
);
}
