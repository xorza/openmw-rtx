#pragma once

#include <osg/Vec3d>
#include <osg/Vec3f>

class btCollisionObject;
class btCollisionWorld;

namespace MWPhysics
{
    class Actor;

    struct ActorTracer
    {
        osg::Vec3d mEndPos;
        osg::Vec3f mPlaneNormal;
        osg::Vec3d mHitPoint;
        const btCollisionObject* mHitObject{};

        float mFraction{};

        void doTrace(const btCollisionObject* actor, const osg::Vec3d& start, const osg::Vec3d& end,
            const btCollisionWorld* world, bool attemptShortTrace = false);
        void findGround(
            const Actor* actor, const osg::Vec3d& start, const osg::Vec3d& end, const btCollisionWorld* world);
    };
}
