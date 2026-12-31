#include <gtest/gtest.h>

#include <BulletCollision/CollisionShapes/btBoxShape.h>
#include <LinearMath/btVector3.h>
#include <osg/Vec3f>

#include <apps/openmw/mwclass/creature.hpp>
#include <apps/openmw/mwclass/npc.hpp>
#include <apps/openmw/mwphysics/actorshape.hpp>
#include <apps/openmw/mwworld/livecellref.hpp>
#include <apps/openmw/mwworld/ptr.hpp>
#include <components/esm3/cellref.hpp>
#include <components/esm3/loadcrea.hpp>
#include <components/esm3/loadnpc.hpp>
#include <components/nav/types/agentbounds.hpp>
#include <components/nav/types/collisionshapetype.hpp>
#include <components/resource/bulletshape.hpp>

namespace MWPhysics {
namespace {
Resource::BulletShape makeMesh() {
    Resource::BulletShape shape;
    shape.mCollisionShape = Resource::CollisionShapePtr(new btBoxShape(btVector3(10.0, 20.0, 30.0)));
    return shape;
}

/// **A creature's size is the box its model states, or its mesh's where it states none**, by the record's scale and
/// by the reference's: a mesh of 10 by 20 by 30 half its size, twice as large by the record and half as large again by
/// the reference, is 30 by 60 by 90, and it stands with its feet at the reference, its middle 30 up before the scale.
TEST(ActorShapeTest, aCreatureIsAsLargeAsItsBoxOrItsMesh) {
    MWClass::Creature::registerSelf();
    ESM::Creature record;
    record.blank();
    record.mScale = 2.0f;
    ESM::CellRef cellRef;
    cellRef.blank();
    cellRef.mScale = 1.5f;
    MWWorld::LiveCellRef<ESM::Creature> reference(cellRef, &record);
    const MWWorld::Ptr creature(&reference);

    Resource::BulletShape shape = makeMesh();
    const ActorBox ofMesh = getActorBox(creature, shape);
    EXPECT_EQ(ofMesh.mHalfExtents, osg::Vec3f(10.0f, 20.0f, 30.0f));
    EXPECT_EQ(ofMesh.mCentre, osg::Vec3f(0.0f, 0.0f, 30.0f));
    // Twice as long as wide, so it turns with the creature, whatever the player asks for.
    EXPECT_EQ(
        getActorBounds(creature, shape, Nav::CollisionShapeType::Aabb),
        (Nav::AgentBounds{ Nav::CollisionShapeType::RotatingBox, osg::Vec3f(30.0f, 60.0f, 90.0f) })
    );

    shape.mCollisionBox.mExtents = osg::Vec3f(1.0f, 2.0f, 3.0f);
    shape.mCollisionBox.mCenter = osg::Vec3f(4.0f, 5.0f, 6.0f);
    const ActorBox stated = getActorBox(creature, shape);
    EXPECT_EQ(stated.mHalfExtents, osg::Vec3f(1.0f, 2.0f, 3.0f));
    EXPECT_EQ(stated.mCentre, osg::Vec3f(4.0f, 5.0f, 6.0f));
    EXPECT_EQ(
        getActorBounds(creature, shape, Nav::CollisionShapeType::Aabb).mHalfExtents, osg::Vec3f(3.0f, 6.0f, 9.0f)
    );
}

/// **A box that turns is an oblong's or one's off its middle**: up to a tenth longer than wide, either way, an actor
/// collides as the player asks.
TEST(ActorShapeTest, onlyASquareBoxAboutItsMiddleIsWhatThePlayerAsks) {
    using enum Nav::CollisionShapeType;

    const struct {
        const char* mName = nullptr;
        ActorBox mBox;
        bool mIsAsked = false;
    } cases[] = {
        { "square", { .mCentre = { 0, 0, 5 }, .mHalfExtents = { 10, 10, 30 } }, true },
        { "a tenth wider", { .mCentre = {}, .mHalfExtents = { 11, 10, 30 } }, true },
        { "wider still", { .mCentre = {}, .mHalfExtents = { 11.5f, 10, 30 } }, false },
        { "longer", { .mCentre = {}, .mHalfExtents = { 10, 11.5f, 30 } }, false },
        { "off its middle", { .mCentre = { 1, 0, 0 }, .mHalfExtents = { 10, 10, 30 } }, false },
        { "off its middle the other way", { .mCentre = { 0, 1, 0 }, .mHalfExtents = { 10, 10, 30 } }, false },
        { "flat", { .mCentre = {}, .mHalfExtents = { 10, 0, 30 } }, false },
    };

    for (const auto& [name, box, isAsked] : cases) {
        SCOPED_TRACE(name);
        for (const Nav::CollisionShapeType asked : { Aabb, RotatingBox, Cylinder }) {
            EXPECT_EQ(getActorShapeType(box, asked), isAsked ? asked : RotatingBox);
        }
    }
}

/// A person is made of body parts, whose mesh says nothing of a size: one with no box has none.
TEST(ActorShapeTest, aPersonIsNotAsLargeAsItsMesh) {
    MWClass::Npc::registerSelf();
    ESM::NPC record;
    record.blank();
    ESM::CellRef cellRef;
    cellRef.blank();
    MWWorld::LiveCellRef<ESM::NPC> reference(cellRef, &record);
    EXPECT_EQ(getActorBox(MWWorld::Ptr(&reference), makeMesh()).mHalfExtents, osg::Vec3f());
}
} // namespace
} // namespace MWPhysics
