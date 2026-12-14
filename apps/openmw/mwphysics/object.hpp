#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <type_traits>

#include <LinearMath/btTransform.h>
#include <osg/Matrixf>

#include "ptrholder.hpp"

namespace Resource
{
    class BulletShapeInstance;
}

namespace MWPhysics
{
    class PhysicsTaskScheduler;

    enum ScriptedCollisionType : std::uint8_t
    {
        ScriptedCollisionType_Actor = 1,
        // Note that this isn't 3, colliding with a player doesn't count as colliding with an actor
        ScriptedCollisionType_Player = 2
    };

    using GetNodeTransformRelativeToBase
        = std::function<std::optional<osg::Matrixf>(const MWWorld::Ptr& ptr, std::int32_t nifRecordIndex)>;

    class Object final : public PtrHolder
    {
    public:
        Object(const MWWorld::Ptr& ptr, std::shared_ptr<Resource::BulletShapeInstance> shapeInstance,
            const osg::Quat& rotation, std::int32_t collisionType, PhysicsTaskScheduler* scheduler);
        ~Object() override;

        const std::shared_ptr<Resource::BulletShapeInstance>& getShapeInstance() const;
        void setScale(float scale);
        void setRotation(const osg::Quat& quat);
        void updatePosition();
        void commitPositionChange();
        btTransform getTransform() const;
        /// Return solid flag. Not used by the object itself, true by default.
        bool isSolid() const;
        void setSolid(bool solid);
        bool isAnimated() const;
        /// @brief update object shape
        /// @return true if shape changed
        bool animateCollisionShapes(const GetNodeTransformRelativeToBase& getNodeTransform);
        bool collidedWith(ScriptedCollisionType type) const;
        void addCollision(ScriptedCollisionType type);

    private:
        struct alignas(std::uint64_t) ScriptedCollisionState
        {
            std::uint32_t mFrame = 0;
            std::uint32_t mFlags = 0;
        };
        static_assert(sizeof(ScriptedCollisionState) == sizeof(std::uint64_t));
        static_assert(std::has_unique_object_representations_v<ScriptedCollisionState>);

        std::shared_ptr<Resource::BulletShapeInstance> mShapeInstance;
        bool mSolid;
        btVector3 mScale;
        osg::Vec3d mPosition;
        osg::Quat mRotation;
        bool mScaleUpdatePending = false;
        bool mTransformUpdatePending = false;
        mutable std::mutex mPositionMutex;
        PhysicsTaskScheduler* mTaskScheduler;
        std::atomic<ScriptedCollisionState> mScriptedCollisions{ ScriptedCollisionState{} };
    };
}
