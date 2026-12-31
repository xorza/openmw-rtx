#include <gtest/gtest.h>

#include <osg/Vec3f>

#include <apps/openmw/mwmechanics/displacement.hpp>

namespace MWMechanics {
namespace {
/// **An actor is displaced once it stands farther off than its tolerance**, whichever way it went, and is judged from
/// where it stands from then on.
TEST(MWMechanicsDisplacementTest, anActorFartherOffThanItsToleranceIsDisplaced) {
    Displacement displacement;
    EXPECT_FALSE(displacement.update(osg::Vec3f(5000, 0, 0), 41)) << "nothing is known of where it was";
    EXPECT_FALSE(displacement.update(osg::Vec3f(5041, 0, 0), 41));
    EXPECT_TRUE(displacement.update(osg::Vec3f(5041, -42, 0), 41));
    EXPECT_FALSE(displacement.update(osg::Vec3f(5041, -42, 0), 41));
    EXPECT_TRUE(displacement.update(osg::Vec3f(5041, -42, 42), 41));

    displacement.clear();
    EXPECT_FALSE(displacement.update(osg::Vec3f(), 41));
}

/// **A walk is held against the frames it was walked in.** A long frame, with a tolerance of 100, shows its 90 units in
/// the next or, late, in the one after; both are short, with 41. A third frame has the short ones' alone.
TEST(MWMechanicsDisplacementTest, theWalkOfALongFrameIsNoDisplacement) {
    const osg::Vec3f walked(90, 0, 0);
    Displacement next;
    next.update(osg::Vec3f(), 41);
    next.update(osg::Vec3f(), 100);
    EXPECT_FALSE(next.update(walked, 41));

    Displacement late;
    late.update(osg::Vec3f(), 41);
    late.update(osg::Vec3f(), 100);
    late.update(osg::Vec3f(), 41);
    EXPECT_FALSE(late.update(walked, 41));

    Displacement pushed;
    pushed.update(osg::Vec3f(), 100);
    pushed.update(osg::Vec3f(), 41);
    pushed.update(osg::Vec3f(), 41);
    EXPECT_TRUE(pushed.update(walked, 41));
}
} // namespace
} // namespace MWMechanics
