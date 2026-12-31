#include <array>
#include <cstdint>

#include <gtest/gtest.h>

#include <osg/Vec3f>

#include <components/nav/polygons/heightfield.hpp>
#include <components/nav/polygons/openfield.hpp>

namespace Nav::Tests {
namespace {
/// **Every floor of a column is joined to those beside it, however many are under it.** Two columns of 200 floors, 40
/// voxels apart and the second's a voxel higher, for a walker of 20 that climbs 5.
TEST(NavOpenFieldTest, aFloorIsJoinedHoweverManyAreUnderIt) {
    constexpr std::int32_t floors = 200;
    Heightfield field(
        { .mAcross = 2,
            .mRows = 1,
            .mLeast = osg::Vec3f(),
            .mMost = osg::Vec3f(2, 8191, 1),
            .mCellSide = 1.0f,
            .mCellHeight = 1.0f }
    );
    for (std::int32_t column = 0; column < 2; ++column) {
        for (std::int32_t floor = 0; floor < floors; ++floor) {
            const std::int32_t lower = 40 * floor + column;
            field.addSpan(column, 0, { .mLower = lower, .mUpper = lower + 1, .mArea = 1 }, 5);
        }
    }
    const OpenField open = openSpans(field, 20, 5);
    ASSERT_EQ(open.getCount(), 2u * floors);
    constexpr std::uint32_t none = OpenField::sNone;
    for (std::uint32_t floor = 0; floor < floors; ++floor) {
        EXPECT_EQ(open.mNeighbours[floor], (std::array{ none, none, floor + floors, none }));
        EXPECT_EQ(open.mNeighbours[floor + floors], (std::array{ floor, none, none, none }));
    }
}
} // namespace
} // namespace Nav::Tests
