#pragma once

#include <memory>
#include <mutex>
#include <utility>

#include <BulletCollision/CollisionDispatch/btCollisionObject.h>
#include <osg/Vec3d>

#include <apps/openmw/mwworld/ptr.hpp>
#include <components/misc/worldposition.hpp>

namespace MWPhysics
{
    class PtrHolder
    {
    public:
        explicit PtrHolder(const MWWorld::Ptr& ptr, const Misc::WorldPosition& position)
            : mPtr(ptr)
            , mSimulationPosition(position)
            , mPosition(position.fromOrigin())
            , mPreviousPosition(position.fromOrigin())
        {
        }

        virtual ~PtrHolder() = default;

        void updatePtr(const MWWorld::Ptr& updated) { mPtr = updated; }

        MWWorld::Ptr getPtr() const { return mPtr; }

        btCollisionObject* getCollisionObject() const { return mCollisionObject.get(); }

        void setVelocity(osg::Vec3f velocity) { mVelocity = velocity; }

        osg::Vec3f velocity() { return std::exchange(mVelocity, osg::Vec3f()); }

        void setSimulationPosition(const Misc::WorldPosition& position) { mSimulationPosition = position; }

        Misc::WorldPosition getSimulationPosition() const { return mSimulationPosition; }

        void setPosition(const osg::Vec3d& position)
        {
            mPreviousPosition = mPosition;
            mPosition = position;
        }

        osg::Vec3d getPosition() const { return mPosition; }

        osg::Vec3d getPreviousPosition() const { return mPreviousPosition; }

    protected:
        MWWorld::Ptr mPtr;
        std::unique_ptr<btCollisionObject> mCollisionObject;
        osg::Vec3f mVelocity;
        Misc::WorldPosition mSimulationPosition;
        osg::Vec3d mPosition;
        osg::Vec3d mPreviousPosition;
    };
}
