#include <cstddef>
#include <optional>
#include <span>

#include <gtest/gtest.h>

#include <apps/openmw/mwclass/activator.hpp>
#include <apps/openmw/mwclass/container.hpp>
#include <apps/openmw/mwclass/door.hpp>
#include <apps/openmw/mwclass/light.hpp>
#include <apps/openmw/mwclass/misc.hpp>
#include <apps/openmw/mwclass/static.hpp>
#include <apps/openmw/mwphysics/collisiontype.hpp>
#include <apps/openmw/mwphysics/objectcollision.hpp>
#include <apps/openmw/mwworld/livecellref.hpp>
#include <apps/openmw/mwworld/ptr.hpp>
#include <components/esm3/cellref.hpp>
#include <components/esm3/loadacti.hpp>
#include <components/esm3/loadcont.hpp>
#include <components/esm3/loaddoor.hpp>
#include <components/esm3/loadligh.hpp>
#include <components/esm3/loadmisc.hpp>
#include <components/esm3/loadstat.hpp>
#include <components/resource/bulletshape.hpp>
#include <components/resource/bulletshapemanager.hpp>
#include <components/resource/resourcesystem.hpp>
#include <components/testing/util.hpp>
#include <components/threads/threadsystem.hpp>
#include <components/vfs/pathutil.hpp>
#include <components/vitals/board.hpp>

namespace MWPhysics {
namespace {
constexpr VFS::Path::NormalizedView sWall("wall.osgt");
constexpr VFS::Path::NormalizedView sAir("air.osgt");

struct ObjectCollisionTest : testing::Test {
    TestingOpenMW::VFSTestFile mWall{ R"(#Ascii Scene
#Version 161
#Generator OpenMW 1.0
osg::Geode {
    UniqueID 1
    Name "Collision"
    NodeMask 0
    Drawables 1 { osg::Geometry {
        UniqueID 2
        PrimitiveSetList 1 { osg::DrawArrays { UniqueID 3 Mode TRIANGLES First 0 Count 3 } }
        VertexArray TRUE { osg::Vec3Array { UniqueID 4 Binding BIND_PER_VERTEX vector 3 { 0 0 0 1 0 0 0 1 0 } } }
    } }
}
)" };
    TestingOpenMW::VFSTestFile mAir{ R"(#Ascii Scene
#Version 161
#Generator OpenMW 1.0
osg::Group {
    UniqueID 1
}
)" };
    std::unique_ptr<VFS::Manager> mVfs = TestingOpenMW::createTestVFS({ { sWall, &mWall }, { sAir, &mAir } });
    Threads::ThreadSystem mThreads{ 2 };
    Vitals::Board mBoard{ std::span<std::byte>() };
    Resource::ResourceSystem mResources{ mThreads, mBoard, mVfs.get(), 1.0, nullptr };
    Resource::BulletShapeManager mShapes{ mVfs.get(), mResources.getSceneManager(), mResources.getNifFileManager(),
        mResources.getCacheBudget() };

    template <class Class, class Record>
    std::optional<ObjectCollision> load(const Record& record, const VFS::Path::NormalizedView model = sWall) {
        Class::registerSelf();
        ESM::CellRef cellRef;
        cellRef.blank();
        MWWorld::LiveCellRef<Record> reference(cellRef, &record);
        return loadObjectCollision(MWWorld::Ptr(&reference), model, mShapes, *mVfs);
    }

    template <class Class, class Record>
    std::optional<CollisionType> loadType() {
        Record record;
        record.blank();
        const std::optional<ObjectCollision> collision = load<Class>(record);
        return collision.has_value() ? std::optional(collision->mType) : std::nullopt;
    }
};

/// **What an object collides as is its class's word**: a door as one, what can be picked up as nothing, a lamp among
/// it, and the rest as part of the world.
TEST_F(ObjectCollisionTest, anObjectCollidesAsItsClassSays) {
    EXPECT_EQ((loadType<MWClass::Static, ESM::Static>()), CollisionType_World);
    EXPECT_EQ((loadType<MWClass::Activator, ESM::Activator>()), CollisionType_World);
    EXPECT_EQ((loadType<MWClass::Container, ESM::Container>()), CollisionType_World);
    EXPECT_EQ((loadType<MWClass::Door, ESM::Door>()), CollisionType_Door);
    EXPECT_EQ((loadType<MWClass::Miscellaneous, ESM::Miscellaneous>()), std::nullopt);
    EXPECT_EQ((loadType<MWClass::Light, ESM::Light>()), CollisionType_World);

    ESM::Light lamp;
    lamp.blank();
    lamp.mData.mFlags = ESM::Light::Carry;
    EXPECT_FALSE(load<MWClass::Light>(lamp).has_value());
}

/// A model with nothing to collide with leaves nothing to add.
TEST_F(ObjectCollisionTest, aModelWithNoShapeCollidesWithNothing) {
    ESM::Static record;
    record.blank();
    EXPECT_FALSE(load<MWClass::Static>(record, sAir).has_value());
    const std::optional<ObjectCollision> wall = load<MWClass::Static>(record, sWall);
    ASSERT_TRUE(wall.has_value());
    EXPECT_NE(wall->mShape->mCollisionShape, nullptr);
}

/// **A shape made for the eye or the camera alone says so in place of the class**, a door's as well.
TEST_F(ObjectCollisionTest, aShapeForTheEyeOrTheCameraIsThatAlone) {
    ESM::Door door;
    door.blank();
    for (const auto& [shape, expected] : { std::pair(Resource::VisualCollisionType::None, CollisionType_Door),
             std::pair(Resource::VisualCollisionType::Default, CollisionType_VisualOnly),
             std::pair(Resource::VisualCollisionType::Camera, CollisionType_CameraOnly) }) {
        SCOPED_TRACE(expected);
        mShapes.clearCache();
        const std::shared_ptr<Resource::BulletShapeInstance> next = mShapes.cacheInstance(sWall);
        ASSERT_NE(next, nullptr);
        next->mVisualCollisionType = shape;

        const std::optional<ObjectCollision> collision = load<MWClass::Door>(door);
        ASSERT_TRUE(collision.has_value());
        EXPECT_EQ(collision->mShape, next);
        EXPECT_EQ(collision->mType, expected);
    }
}
} // namespace
} // namespace MWPhysics
