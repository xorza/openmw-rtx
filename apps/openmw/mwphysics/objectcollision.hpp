#pragma once

#include <memory>
#include <optional>

#include <components/vfs/pathutil.hpp>

#include "collisiontype.hpp"

namespace MWWorld {
class ConstPtr;
}

namespace Resource {
class BulletShapeInstance;
class BulletShapeManager;
} // namespace Resource

namespace VFS {
class Manager;
}

namespace MWPhysics {
/// What an object that is no actor collides with, and as what.
struct ObjectCollision {
    /// Unscaled, and never without its collision shape.
    std::shared_ptr<Resource::BulletShapeInstance> mShape;
    CollisionType mType;
};

/// None for what things pass through: by its class (`MWWorld::Class::getCollisionType`), or as `model` has no shape.
/// A shape made for the eye or the camera alone says so in place of the class.
std::optional<ObjectCollision> loadObjectCollision(
    const MWWorld::ConstPtr& ptr,
    VFS::Path::NormalizedView model,
    Resource::BulletShapeManager& shapes,
    const VFS::Manager& vfs
);
} // namespace MWPhysics
