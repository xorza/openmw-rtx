#pragma once

#include <vector>

#include <osg/Array>
#include <osg/Geometry>
#include <osg/PrimitiveSet>
#include <osg/ref_ptr>

#include <apps/openmw/mwworld/ptr.hpp>

namespace osg {
class Group;
}

namespace Resource {
class SceneManager;
}

namespace MWRender {
/// Shows the path each active actor walks, over the world. Read off the actors every frame it is shown and nothing
/// kept of one, so no line outlives its walk; no actor is read while it is hidden.
class ActorsPaths {
public:
    ActorsPaths(osg::ref_ptr<osg::Group> root, Resource::SceneManager& sceneManager, bool enabled);
    ~ActorsPaths();
    ActorsPaths(const ActorsPaths&) = delete;
    ActorsPaths& operator=(const ActorsPaths&) = delete;

    /// Whether the paths are shown from here on.
    bool toggle();

    void update();

private:
    osg::ref_ptr<osg::Group> mRootNode;
    osg::ref_ptr<osg::Vec3Array> mVertices;
    osg::ref_ptr<osg::Vec4Array> mColours;
    osg::ref_ptr<osg::DrawArrays> mLines;
    osg::ref_ptr<osg::Geometry> mGeometry;
    std::vector<MWWorld::Ptr> mActors;
    bool mEnabled = false;
};
} // namespace MWRender
