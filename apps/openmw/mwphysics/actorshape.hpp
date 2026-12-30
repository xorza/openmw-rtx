#pragma once

#include <memory>

#include <osg/Vec3f>

#include <components/nav/types/agentbounds.hpp>
#include <components/nav/types/collisionshapetype.hpp>
#include <components/vfs/pathutil.hpp>

namespace MWWorld {
class ConstPtr;
}

namespace Resource {
class BulletShapeManager;
struct BulletShape;
} // namespace Resource

namespace VFS {
class Manager;
}

namespace MWPhysics {
/// The shape an actor drawn with `model` collides by, or null where there is none to load.
std::shared_ptr<const Resource::BulletShape> loadActorShape(
    const MWWorld::ConstPtr& ptr,
    VFS::Path::NormalizedView model,
    Resource::BulletShapeManager& shapes,
    const VFS::Manager& vfs
);

/// The box an actor stands in, before its scale.
struct ActorBox {
    osg::Vec3f mCentre;
    osg::Vec3f mHalfExtents;
};

/// The box `shape` states, or for a creature whose model states none, the one its mesh fills.
ActorBox getActorBox(const MWWorld::ConstPtr& ptr, const Resource::BulletShape& shape);

/// What an actor of `box` collides as where the player asks for `asked`: a box that turns with it, where its own is off
/// its middle or a tenth longer than wide.
Nav::CollisionShapeType getActorShapeType(const ActorBox& box, Nav::CollisionShapeType asked);

/// What an actor collides and paths at: its box, scaled.
Nav::AgentBounds getActorBounds(
    const MWWorld::ConstPtr& ptr,
    const Resource::BulletShape& shape,
    Nav::CollisionShapeType asked
);

/// What an actor's collisions, or its picture where `rendering`, are scaled by.
osg::Vec3f getActorScale(const MWWorld::ConstPtr& ptr, bool rendering);
} // namespace MWPhysics
