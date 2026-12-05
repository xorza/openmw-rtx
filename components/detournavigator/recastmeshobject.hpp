#pragma once

#include <functional>
#include <memory>
#include <vector>

#include <LinearMath/btTransform.h>

#include <components/resource/bulletshape.hpp>

#include "areatype.hpp"

class btCollisionShape;
class btCompoundShape;

namespace DetourNavigator
{
    class CollisionShape
    {
    public:
        CollisionShape(std::shared_ptr<const Resource::BulletShapeInstance> instance, const btCollisionShape& shape)
            : mInstance(std::move(instance))
            , mShape(shape)
        {
        }

        const std::shared_ptr<const Resource::BulletShapeInstance>& getInstance() const { return mInstance; }
        const btCollisionShape& getShape() const { return mShape; }

    private:
        std::shared_ptr<const Resource::BulletShapeInstance> mInstance;
        std::reference_wrapper<const btCollisionShape> mShape;
    };

    class ChildRecastMeshObject
    {
    public:
        ChildRecastMeshObject(const btCollisionShape& shape, const btTransform& transform, const AreaType areaType);

        bool update(const btTransform& transform, const AreaType areaType);

        const btCollisionShape& getShape() const { return mShape; }

        const btTransform& getTransform() const { return mTransform; }

        AreaType getAreaType() const { return mAreaType; }

        /// A compound shape's parts as they stood when this was last told, which the shape itself does not keep.
        const std::vector<ChildRecastMeshObject>& getChildren() const { return mChildren; }

        /// Whether two held states of one shape are the same pose, area, scale and parts.
        friend bool operator==(const ChildRecastMeshObject& left, const ChildRecastMeshObject& right);

    private:
        std::reference_wrapper<const btCollisionShape> mShape;
        btTransform mTransform;
        AreaType mAreaType;
        btVector3 mLocalScaling;
        std::vector<ChildRecastMeshObject> mChildren;
    };

    class RecastMeshObject
    {
    public:
        RecastMeshObject(const CollisionShape& shape, const btTransform& transform, const AreaType areaType);

        bool update(const btTransform& transform, const AreaType areaType) { return mImpl.update(transform, areaType); }

        const std::shared_ptr<const Resource::BulletShapeInstance>& getInstance() const { return mInstance; }

        const btCollisionShape& getShape() const { return mImpl.getShape(); }

        const btTransform& getTransform() const { return mImpl.getTransform(); }

        AreaType getAreaType() const { return mImpl.getAreaType(); }

        const ChildRecastMeshObject& getRoot() const { return mImpl; }

        friend bool operator==(const RecastMeshObject& left, const RecastMeshObject& right)
        {
            return left.mImpl == right.mImpl;
        }

    private:
        std::shared_ptr<const Resource::BulletShapeInstance> mInstance;
        ChildRecastMeshObject mImpl;
    };
}
