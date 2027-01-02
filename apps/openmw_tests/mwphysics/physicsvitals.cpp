#include <cstddef>
#include <span>
#include <vector>

#include <gtest/gtest.h>

#include <apps/openmw/mwphysics/mtphysics.hpp>
#include <apps/openmw/mwphysics/physicsvitals.hpp>
#include <components/vitals/board.hpp>
#include <components/vitals/incident.hpp>

namespace MWPhysics {
namespace {
/// **Fewer steps than the time asked for is behind**, and as many is not, nor none where none was due.
TEST(MWPhysicsVitalsTest, fewerStepsThanAreDueIsBehind) {
    Vitals::Board board{ std::span<std::byte>() };
    PhysicsVitals vitals(board);
    std::vector<Vitals::Incident> raised;

    vitals.tell(PhysicsSteps{ .mTaken = 0, .mDue = 0 });
    vitals.tell(PhysicsSteps{ .mTaken = 2, .mDue = 2 });
    board.takeRaised(raised);
    EXPECT_TRUE(raised.empty());

    vitals.tell(PhysicsSteps{ .mTaken = 1, .mDue = 2 });
    vitals.tell(PhysicsSteps{ .mTaken = 2, .mDue = 5 });
    board.takeRaised(raised);
    ASSERT_EQ(raised.size(), 1u);
    EXPECT_EQ(raised[0].mFlag, &sPhysicsBehind);
    EXPECT_EQ(raised[0].mTimes, 2u);
    EXPECT_EQ(raised[0].mNote, "2 of 5") << "the frame that left the most out";
    EXPECT_EQ(raised[0].mWorst, 3.0);
}
} // namespace
} // namespace MWPhysics
