#include <vector>

#include <gtest/gtest.h>

#include <osg/Vec3f>

#include <apps/openmw/mwmechanics/pathfinding.hpp>

namespace MWMechanics {
namespace {
/// **What a path was asked for goes with the path**: none before it, the goal and how it was found while it stands, a
/// new goal where it is drawn out past its end, and none again once it is cleared.
TEST(MWMechanicsPathFinderTest, aPathKnowsWhatItWasAskedForUntilItIsCleared) {
    PathFinder path;
    EXPECT_FALSE(path.getAnswer().has_value());
    path.setArrived(true);
    EXPECT_FALSE(path.getAnswer().has_value()) << "nothing was asked, so nobody arrived";

    path.buildStraightPath(osg::Vec3f(100, 0, 0));
    ASSERT_TRUE(path.getAnswer().has_value());
    EXPECT_EQ(path.getAnswer()->mOrigin, PathOrigin::Straight);
    EXPECT_EQ(path.getAnswer()->mGoal, osg::Vec3f(100, 0, 0));
    EXPECT_TRUE(path.getAnswer()->mEndsStraight);
    EXPECT_FALSE(path.getAnswer()->mArrived);

    path.extendStraightTo(osg::Vec3f(100, 300, 0));
    EXPECT_EQ(path.getPath(), (std::vector<osg::Vec3f>{ { 100, 0, 0 }, { 100, 300, 0 } }));
    EXPECT_EQ(path.getAnswer()->mOrigin, PathOrigin::Straight);
    EXPECT_EQ(path.getAnswer()->mGoal, osg::Vec3f(100, 300, 0));

    path.setArrived(true);
    EXPECT_TRUE(path.getAnswer()->mArrived);
    path.buildStraightPath(osg::Vec3f(7, 0, 0));
    EXPECT_FALSE(path.getAnswer()->mArrived) << "a new path is yet to be walked";
    EXPECT_EQ(path.getPath(), (std::vector<osg::Vec3f>{ { 7, 0, 0 } }));

    path.clearPath();
    EXPECT_FALSE(path.getAnswer().has_value());
    EXPECT_FALSE(path.isPathConstructed());
}
} // namespace
} // namespace MWMechanics
