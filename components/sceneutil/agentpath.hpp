#pragma once

#include <deque>

#include <osg/ref_ptr>

namespace osg {
class Group;
class Vec3f;
class StateSet;
} // namespace osg

namespace DetourNavigator {
struct RecastSettings;
struct AgentBounds;
} // namespace DetourNavigator

namespace SceneUtil {
osg::ref_ptr<osg::Group> createAgentPathGroup(
    const std::deque<osg::Vec3f>& path,
    const DetourNavigator::AgentBounds& agentBounds,
    const osg::Vec3f& start,
    const osg::Vec3f& end,
    const DetourNavigator::RecastSettings& settings,
    const osg::ref_ptr<osg::StateSet>& debugDrawStateSet
);
}
