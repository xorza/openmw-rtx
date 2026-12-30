#include <cstddef>
#include <vector>

#include <gtest/gtest.h>

#include <osg/Vec2f>
#include <osg/Vec3f>

#include <apps/openmw/mwmechanics/movement.hpp>
#include <apps/openmw/mwmechanics/obstacle.hpp>
#include <apps/openmw/mwworld/movementdirection.hpp>

namespace MWMechanics {
namespace {
/// The ways an actor that never gets anywhere dodges, `count` times over: held on one spot at a walk, in steps of a
/// second. Stuck takes 1.5 s of it and a dodge 1 s.
std::vector<osg::Vec2f> dodge(std::size_t count, MWWorld::MovementDirectionFlags supported) {
    const osg::Vec3f position;
    const osg::Vec3f destination(1000, 0, 0);
    ObstacleCheck check;
    std::vector<osg::Vec2f> result;
    bool evaded = false;
    // A dodge every three steps at most: noticed, stuck, over. One step more starts the check.
    for (std::size_t step = 0; step <= 3 * count; ++step) {
        check.update(position, 100, destination, 1, supported);
        if (check.isEvading() && !evaded) {
            Movement movement;
            check.takeEvasiveAction(movement);
            result.emplace_back(movement.mPosition[0], movement.mPosition[1]);
        }
        evaded = check.isEvading();
    }
    return result;
}

/// **An actor stuck again dodges another way**, each it has an animation for in turn: right and forward, right, right
/// and back, back, left and back, left, left and forward, and round again.
TEST(MWMechanicsObstacleCheckTest, anActorStuckAgainDodgesTheNextWay) {
    using namespace MWWorld;
    const MovementDirectionFlags all = MovementDirectionFlag_Forward | MovementDirectionFlag_Back
        | MovementDirectionFlag_Left | MovementDirectionFlag_Right;
    EXPECT_EQ(
        dodge(8, all),
        (std::vector<osg::Vec2f>{
            { 1, 1 }, { 1, 0 }, { 1, -1 }, { 0, -1 }, { -1, -1 }, { -1, 0 }, { -1, 1 }, { 1, 1 } })
    );
    EXPECT_EQ(
        dodge(4, MovementDirectionFlag_Back), (std::vector<osg::Vec2f>{ { 1, -1 }, { 0, -1 }, { -1, -1 }, { 1, -1 } })
    );
    EXPECT_EQ(dodge(3, MovementDirectionFlag_Forward), (std::vector<osg::Vec2f>{ { 1, 1 }, { -1, 1 }, { 1, 1 } }));
    EXPECT_EQ(dodge(3, MovementDirectionFlag_Left), (std::vector<osg::Vec2f>(3, osg::Vec2f(-1, 0))));
    // With no animation at all the way stays the one it had.
    EXPECT_EQ(dodge(2, 0), (std::vector<osg::Vec2f>(2, osg::Vec2f(-1, 1))));
}
} // namespace
} // namespace MWMechanics
