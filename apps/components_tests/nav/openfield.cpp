#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

#include <gtest/gtest.h>

#include <glm/vec3.hpp>

#include <components/nav/polygons/openfield.hpp>
#include <components/nav/polygons/solidbuilder.hpp>

namespace Nav::Tests {
namespace {
/// A field of flat floors in voxels of one unit, each a column's spans by their tops and areas from the bottom up.
class Floors {
public:
    Floors(const std::int32_t across, const std::int32_t rows)
        : mBuilder(
              { .mAcross = across,
                  .mRows = rows,
                  .mLeast = glm::vec3(),
                  .mMost = glm::vec3(static_cast<float>(across), 9000, static_cast<float>(rows)),
                  .mCellSide = 1.0f,
                  .mCellHeight = 1.0f }
          ) {}

    void add(const std::int32_t column, const std::int32_t row, const std::int32_t top, const std::uint8_t area = 1) {
        mBuilder.add(column, row, { .mLower = top - 1, .mUpper = top, .mArea = area }, 5);
    }

    OpenField open(const std::int32_t radius = 0, const std::int32_t height = 20) const {
        OpenField field;
        openGround(mBuilder.build(), { .mHeight = height, .mRadius = radius, .mClimb = 5 }, field);
        return field;
    }

private:
    SolidBuilder mBuilder;
};

/// **Every floor of a column is joined to those beside it, however many are under it.** Columns of 200 floors, 40
/// voxels apart and those on the right a voxel higher, for a walker of 20 that climbs 5. The two that are no edge of
/// the field hold ground.
TEST(NavOpenFieldTest, aFloorIsJoinedHoweverManyAreUnderIt) {
    constexpr std::int32_t floors = 200;
    Floors field(4, 3);
    for (std::int32_t column = 0; column < 4 * 3; ++column) {
        for (std::int32_t floor = 0; floor < floors; ++floor) {
            field.add(column % 4, column / 4, 40 * floor + 1 + column % 4 / 2);
        }
    }
    const OpenField open = field.open();
    ASSERT_EQ(open.getCount(), 2u * floors);
    constexpr std::uint32_t none = OpenField::sNone;
    for (std::uint32_t floor = 0; floor < floors; ++floor) {
        EXPECT_EQ(open.mNeighbours[floor], (std::array{ none, none, floor + floors, none }));
        EXPECT_EQ(open.mNeighbours[floor + floors], (std::array{ floor, none, none, none }));
    }
}

TEST(NavOpenFieldTest, aStepMustFitThroughBothGaps) {
    Floors field(4, 3);
    for (std::int32_t column = 0; column < 12; ++column) {
        field.add(column % 4, column / 4, 8);
    }
    field.add(2, 1, 4);
    // The gap from 4 to 7 fits a walker of 3 but has no clearance for the step up to 8.
    OpenField open = field.open(0, 3);
    ASSERT_TRUE(std::ranges::equal(open.mFloors, std::array<std::uint16_t, 3>{ 8, 4, 8 }));
    EXPECT_EQ(open.mNeighbours[0][2], 2u);
    EXPECT_EQ(open.mNeighbours[1][0], OpenField::sNone);
    EXPECT_EQ(open.mNeighbours[2][0], 0u);

    // Two columns leave no interior. Even the column sentinel must forget the preceding field.
    const std::size_t capacity = open.mNeighbours.capacity();
    const SolidBuilder narrow({ .mAcross = 2, .mRows = 3, .mLeast = {}, .mMost = {} });
    openGround(narrow.build(), { .mHeight = 3, .mClimb = 5 }, open);
    EXPECT_TRUE(std::ranges::equal(open.mColumns, std::array<std::uint32_t, 7>{}));
    EXPECT_TRUE(open.mFloors.empty());
    EXPECT_TRUE(open.mAreas.empty());
    EXPECT_TRUE(open.mNeighbours.empty());
    EXPECT_EQ(open.mNeighbours.capacity(), capacity);
}

TEST(NavOpenFieldTest, aStepTallerThanTheWalkerCanReachTwoFloorsOnOneSide) {
    Floors field(3, 3);
    field.add(1, 1, 10);
    field.add(1, 0, 10);
    field.add(1, 2, 10);
    field.add(2, 1, 10);
    field.add(0, 1, 9);
    field.add(0, 1, 15);

    // Below the ceiling at 14, a walker of height 3 sees a drop of 15 - 9, beyond the step of 5.
    // At height 4 the gap closes. Only the step from 10 to 15 remains.
    EXPECT_TRUE(field.open(0, 3).mFloors.empty());
    for (const std::int32_t height : { 4, 5, 6 }) {
        SCOPED_TRACE(height);
        EXPECT_TRUE(std::ranges::equal(field.open(0, height).mFloors, std::array<std::uint16_t, 1>{ 10 }));
    }
}

// Alternating the number of buried spans breaks every aligned run without changing reachable ground.
TEST(NavOpenFieldTest, runsAgreeWithIndividualColumns) {
    constexpr std::int32_t across = 51;
    constexpr std::int32_t rows = 29;
    for (const std::int32_t layers : { 1, 2, 3, 29 }) {
        SCOPED_TRACE(layers);
        Floors runs(across, rows);
        Floors individual(across, rows);
        for (std::int32_t row = 0; row < rows; ++row) {
            for (std::int32_t x = 0; x < across; ++x) {
                if ((row == 6 && x == 23) || row == 17) {
                    continue;
                }
                if (x % 2 == 0) {
                    individual.add(x, row, 2, 0);
                }
                const std::int32_t top = 100 + (x + row) % 6 + (x > 32 ? 6 : 0);
                for (Floors* field : { &runs, &individual }) {
                    field->add(x, row, top, (x == 8 && row == 11) ? 0 : 4);
                    for (std::int32_t layer = 1; layer < layers; ++layer) {
                        // 26 leaves 20 for the walker and 5 for the step below a one-voxel span.
                        // A low obstacle inherits the floor's area even on an aligned run.
                        if (layer == 1 && row < 5 && x < 18) {
                            field->add(x, row, top + 5, 0);
                        } else {
                            field->add(x, row, top + (layer == 1 && x == 41 && row == 22 ? 20 : 26 * layer));
                        }
                    }
                }
            }
        }
        for (const std::int32_t radius : { 0, 1, 4 }) {
            SCOPED_TRACE(radius);
            for (const std::int32_t height : { 5, 20 }) {
                SCOPED_TRACE(height);
                const OpenField one = runs.open(radius, height);
                const OpenField other = individual.open(radius, height);
                EXPECT_EQ(one.mColumns, other.mColumns);
                EXPECT_EQ(one.mFloors, other.mFloors);
                EXPECT_EQ(one.mAreas, other.mAreas);
                EXPECT_EQ(one.mNeighbours, other.mNeighbours);
            }
        }
    }
}

/// The floors a walker of 20 that climbs 5 has in the middle of three columns by three, by what stands round it.
TEST(NavOpenFieldTest, aFloorIsOpenWhereAWalkerStands) {
    constexpr std::uint8_t shut = 0;
    constexpr std::uint8_t ground = 4;
    using Floor = std::pair<std::int32_t, std::uint8_t>;

    struct Case {
        const char* mName;
        std::vector<Floor> mMiddle;
        /// The tops beside it, a column each, with nought for none.
        std::array<std::int32_t, 4> mBeside;
        std::vector<Floor> mOpen;
    };

    const Case cases[] = {
        { "level", { { 50, ground } }, { 50, 50, 50, 50 }, { { 50, ground } } },
        { "one side a step down", { { 50, ground } }, { 45, 50, 50, 50 }, { { 50, ground } } },
        { "one side a drop", { { 50, ground } }, { 50, 50, 50, 44 }, {} },
        { "one side a void", { { 50, ground } }, { 50, 0, 50, 50 }, {} },
        { "one side a wall", { { 50, ground } }, { 50, 50, 56, 50 }, { { 50, ground } } },
        { "a slope of the climb", { { 50, ground } }, { 48, 50, 53, 50 }, { { 50, ground } } },
        { "a slope past it", { { 50, ground } }, { 47, 50, 53, 50 }, {} },
        { "a ceiling at its height", { { 50, ground }, { 71, shut } }, { 50, 50, 50, 50 }, { { 50, ground } } },
        { "a ceiling under it", { { 50, ground }, { 70, shut } }, { 50, 50, 50, 50 }, {} },
        { "a low obstacle on a wall's top", { { 45, ground }, { 50, shut } }, { 50, 50, 50, 50 }, { { 50, ground } } },
        { "an obstacle past the climb", { { 44, ground }, { 50, shut } }, { 50, 50, 50, 50 }, {} },
        { "a low obstacle on another", { { 42, ground }, { 46, shut }, { 50, shut } }, { 50, 50, 50, 50 }, {} },
    };
    for (const Case& c : cases) {
        SCOPED_TRACE(c.mName);
        Floors field(3, 3);
        for (const auto& [top, area] : c.mMiddle) {
            field.add(1, 1, top, area);
        }
        constexpr std::array<std::array<std::int32_t, 2>, 4> beside{ { { 0, 1 }, { 1, 2 }, { 2, 1 }, { 1, 0 } } };
        for (std::size_t i = 0; i < beside.size(); ++i) {
            if (c.mBeside[i] != 0) {
                field.add(beside[i][0], beside[i][1], c.mBeside[i], ground);
            }
        }
        const OpenField open = field.open();
        std::vector<Floor> found;
        found.reserve(open.getCount());
        for (std::size_t i = 0; i < open.getCount(); ++i) {
            found.emplace_back(open.mFloors[i], open.mAreas[i]);
        }
        EXPECT_EQ(found, c.mOpen);
    }
}
} // namespace
} // namespace Nav::Tests
