#pragma once

#include <BulletCollision/BroadphaseCollision/btDbvtBroadphase.h>
#include <BulletCollision/CollisionDispatch/btCollisionDispatcher.h>
#include <BulletCollision/CollisionDispatch/btCollisionObject.h>
#include <BulletCollision/CollisionDispatch/btCollisionWorld.h>
#include <BulletCollision/CollisionDispatch/btDefaultCollisionConfiguration.h>
#include <BulletCollision/CollisionShapes/btBoxShape.h>
#include <LinearMath/btVector3.h>
#include <osg/Vec3d>

#include <apps/openmw/mwphysics/collisiontype.hpp>

namespace MWPhysics::Testing
{
    /// A body of twenty units a side far from the world's origin, half a unit over a floor, and a wall across its
    /// way east whose near face stands 99 units from where the body starts.
    class FarRoom
    {
    public:
        // A 256th short of a float along x and a 256th past one along y, where a float steps by a sixteenth and
        // a 128th.
        static constexpr double sX = -966934.37109375;
        static constexpr double sY = 94475.69140625;
        static constexpr double sZ = 8477.25;

        FarRoom()
        {
            mBody.setCollisionShape(&mBodyShape);
            mBody.getWorldTransform().setOrigin(btVector3(sX, sY, sZ));
            mWorld.addCollisionObject(&mBody, CollisionType_Actor, CollisionType_World);

            mWall.setCollisionShape(&mWallShape);
            mWall.getWorldTransform().setOrigin(btVector3(sX + 100.0, sY, sZ));
            mWorld.addCollisionObject(&mWall, CollisionType_World, CollisionType_Actor);

            mFloor.setCollisionShape(&mFloorShape);
            mFloor.getWorldTransform().setOrigin(btVector3(sX, sY, sZ - 11.5));
            mWorld.addCollisionObject(&mFloor, CollisionType_World, CollisionType_Actor);
        }

        FarRoom(const FarRoom&) = delete;
        FarRoom& operator=(const FarRoom&) = delete;

        ~FarRoom()
        {
            mWorld.removeCollisionObject(&mFloor);
            mWorld.removeCollisionObject(&mWall);
            mWorld.removeCollisionObject(&mBody);
        }

        static osg::Vec3d start() { return osg::Vec3d(sX, sY, sZ); }

        btCollisionWorld& getWorld() { return mWorld; }
        const btCollisionWorld& getWorld() const { return mWorld; }
        const btCollisionObject& getBody() const { return mBody; }
        const btCollisionObject& getWall() const { return mWall; }

    private:
        btDefaultCollisionConfiguration mConfiguration;
        btCollisionDispatcher mDispatcher{ &mConfiguration };
        btDbvtBroadphase mBroadphase;
        btCollisionWorld mWorld{ &mDispatcher, &mBroadphase, &mConfiguration };
        btBoxShape mBodyShape{ btVector3(10.0, 10.0, 10.0) };
        btBoxShape mWallShape{ btVector3(1.0, 1000.0, 1000.0) };
        btBoxShape mFloorShape{ btVector3(1000.0, 1000.0, 1.0) };
        btCollisionObject mBody;
        btCollisionObject mWall;
        btCollisionObject mFloor;
    };
}
