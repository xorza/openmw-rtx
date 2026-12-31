#include "actorshape.hpp"

#include <BulletCollision/CollisionShapes/btCollisionShape.h>
#include <LinearMath/btTransform.h>
#include <LinearMath/btVector3.h>

#include <apps/openmw/mwworld/class.hpp>
#include <apps/openmw/mwworld/ptr.hpp>
#include <components/debug/debuglog.hpp>
#include <components/misc/resourcehelpers.hpp>
#include <components/resource/bulletshape.hpp>
#include <components/resource/bulletshapemanager.hpp>

namespace MWPhysics {
std::shared_ptr<const Resource::BulletShape> loadActorShape(
    const MWWorld::ConstPtr& ptr,
    const VFS::Path::NormalizedView model,
    Resource::BulletShapeManager& shapes,
    const VFS::Manager& vfs
) {
    const VFS::Path::Normalized animationMesh = Misc::ResourceHelpers::correctActorModelPath(model, &vfs);
    std::shared_ptr<const Resource::BulletShape> shape = shapes.getShape(animationMesh);

    // Try to get shape from basic model as fallback for creatures
    if (!ptr.getClass().isNpc() && shape && shape->mCollisionBox.mExtents.length2() == 0) {
        if (animationMesh != model) {
            shape = shapes.getShape(model);
        }
    }

    return shape;
}

ActorBox getActorBox(const MWWorld::ConstPtr& ptr, const Resource::BulletShape& shape) {
    ActorBox box{ .mCentre = shape.mCollisionBox.mCenter, .mHalfExtents = shape.mCollisionBox.mExtents };

    // We can not create actor without collisions - he will fall through the
    // ground. In this case we should autogenerate collision box based on mesh
    // shape (NPCs have bodyparts and use a different approach)
    if (!ptr.getClass().isNpc() && box.mHalfExtents.length2() == 0.f) {
        if (shape.mCollisionShape) {
            btTransform transform;
            transform.setIdentity();
            btVector3 min;
            btVector3 max;

            shape.mCollisionShape->getAabb(transform, min, max);
            box.mHalfExtents.x() = static_cast<float>((max[0] - min[0]) / 2.f);
            box.mHalfExtents.y() = static_cast<float>((max[1] - min[1]) / 2.f);
            box.mHalfExtents.z() = static_cast<float>((max[2] - min[2]) / 2.f);

            box.mCentre = osg::Vec3f(0.f, 0.f, box.mHalfExtents.z());
        }

        if (box.mHalfExtents.length2() == 0.f) {
            Log(Debug::Error) << "Error: Failed to calculate bounding box for actor \"" << ptr.getCellRef().getRefId()
                              << "\".";
        }
    }

    return box;
}

Nav::CollisionShapeType getActorShapeType(const ActorBox& box, const Nav::CollisionShapeType asked) {
    const float ratio = box.mHalfExtents.y() == 0.f ? 0.f : box.mHalfExtents.x() / box.mHalfExtents.y();
    const bool isSquare = ratio >= 1.f / 1.1f && ratio <= 1.1f;
    const bool isCentred = box.mCentre.x() == 0.f && box.mCentre.y() == 0.f;
    return isSquare && isCentred ? asked : Nav::CollisionShapeType::RotatingBox;
}

Nav::AgentBounds getActorBounds(
    const MWWorld::ConstPtr& ptr,
    const Resource::BulletShape& shape,
    const Nav::CollisionShapeType asked
) {
    const ActorBox box = getActorBox(ptr, shape);
    return Nav::AgentBounds{ .mShapeType = getActorShapeType(box, asked),
        .mHalfExtents = osg::componentMultiply(box.mHalfExtents, getActorScale(ptr, false)) };
}

osg::Vec3f getActorScale(const MWWorld::ConstPtr& ptr, const bool rendering) {
    const float scale = ptr.getCellRef().getScale();
    osg::Vec3f scaleVec(scale, scale, scale);
    ptr.getClass().adjustScale(ptr, scaleVec, rendering);
    return scaleVec;
}
} // namespace MWPhysics
