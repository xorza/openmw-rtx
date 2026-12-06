#include <memory>

#include <gtest/gtest.h>

#include <BulletCollision/CollisionDispatch/btCollisionObject.h>
#include <BulletCollision/CollisionShapes/btBoxShape.h>
#include <LinearMath/btVector3.h>
#include <osg/Quat>
#include <osg/Vec3d>

#include <apps/openmw/mwclass/static.hpp>
#include <apps/openmw/mwphysics/collisiontype.hpp>
#include <apps/openmw/mwphysics/mtphysics.hpp>
#include <apps/openmw/mwphysics/object.hpp>
#include <apps/openmw/mwworld/livecellref.hpp>
#include <apps/openmw/mwworld/ptr.hpp>
#include <components/esm3/cellref.hpp>
#include <components/esm3/loadstat.hpp>
#include <components/resource/bulletshape.hpp>

#include "farroom.hpp"

namespace MWPhysics
{
    namespace
    {
        /// **What collides stands where its reference does, at a place no float holds**: when it is made, and
        /// again once the reference has moved a 64th of a unit, a quarter of a float's step there.
        TEST(PhysicsObjectTest, anObjectCollidesAtItsReferencesPlace)
        {
            MWClass::Static::registerSelf();
            ESM::Static record;
            record.blank();
            ESM::CellRef cellRef;
            cellRef.blank();
            MWWorld::LiveCellRef<ESM::Static> reference(cellRef, &record);
            const Misc::WorldPosition place(Testing::FarRoom::start() + osg::Vec3d(0.0, 500.0, 0.0));
            reference.mData.setWorldPosition(place);

            Testing::FarRoom room;
            PhysicsTaskScheduler scheduler(1.0f / 60.0f, &room.getWorld());
            auto shape = std::make_shared<Resource::BulletShape>();
            shape->mCollisionShape = Resource::CollisionShapePtr(new btBoxShape(btVector3(1.0, 1.0, 1.0)));
            Object object(
                MWWorld::Ptr(&reference), Resource::makeInstance(shape), osg::Quat(), CollisionType_World, &scheduler);
            const btVector3 made = object.getCollisionObject()->getWorldTransform().getOrigin();
            EXPECT_EQ(made, btVector3(place.x(), place.y(), place.z()));
            EXPECT_EQ(object.getTransform().getOrigin(), made);

            const Misc::WorldPosition moved = place + osg::Vec3d(1.0 / 64.0, 0.0, 0.0);
            reference.mData.setWorldPosition(moved);
            ASSERT_EQ(reference.mData.getPosition().pos[0], static_cast<float>(place.x()));
            object.updatePosition();
            EXPECT_EQ(object.getTransform().getOrigin(), btVector3(moved.x(), moved.y(), moved.z()));
            object.commitPositionChange();
            EXPECT_EQ(object.getCollisionObject()->getWorldTransform().getOrigin(),
                btVector3(moved.x(), moved.y(), moved.z()));
        }
    }
}
