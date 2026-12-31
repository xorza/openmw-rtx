#include "objectcollision.hpp"

#include <utility>

#include <apps/openmw/mwworld/class.hpp>
#include <apps/openmw/mwworld/ptr.hpp>
#include <components/misc/resourcehelpers.hpp>
#include <components/resource/bulletshape.hpp>
#include <components/resource/bulletshapemanager.hpp>

namespace MWPhysics {
namespace {
CollisionType getShapesCollisionType(const Resource::VisualCollisionType shape, const CollisionType object) {
    switch (shape) {
        case Resource::VisualCollisionType::None:
            break;
        case Resource::VisualCollisionType::Default:
            return CollisionType_VisualOnly;
        case Resource::VisualCollisionType::Camera:
            return CollisionType_CameraOnly;
    }
    return object;
}
} // namespace

std::optional<ObjectCollision> loadObjectCollision(
    const MWWorld::ConstPtr& ptr,
    const VFS::Path::NormalizedView model,
    Resource::BulletShapeManager& shapes,
    const VFS::Manager& vfs
) {
    const std::optional<CollisionType> type = ptr.getClass().getCollisionType(ptr);
    if (!type.has_value()) {
        return std::nullopt;
    }

    std::shared_ptr<Resource::BulletShapeInstance> shape = ptr.getClass().useAnim()
        ? shapes.getInstance(Misc::ResourceHelpers::correctActorModelPath(model, &vfs))
        : shapes.getInstance(model);
    if (shape == nullptr || shape->mCollisionShape == nullptr) {
        return std::nullopt;
    }

    const CollisionType shapesType = getShapesCollisionType(shape->mVisualCollisionType, *type);
    return ObjectCollision{ .mShape = std::move(shape), .mType = shapesType };
}
} // namespace MWPhysics
