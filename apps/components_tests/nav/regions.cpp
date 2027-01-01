#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <numbers>
#include <random>
#include <span>
#include <string_view>
#include <vector>

#include <gtest/gtest.h>

#include <glm/vec3.hpp>

#include <components/nav/polygons/openfield.hpp>
#include <components/nav/polygons/regions.hpp>
#include <components/nav/polygons/solidbuilder.hpp>

namespace Nav::Tests {
namespace {
constexpr std::int32_t sClimb = 5;

/// Ground in columns that a wall stands round, so that no floor is on a brink but beside a lower one.
class Ground {
public:
    Ground(const std::int32_t across, const std::int32_t rows, const std::int32_t border = 0)
        : mBorder(border)
        , mBuilder(
              { .mAcross = across + 2,
                  .mRows = rows + 2,
                  .mBorder = border,
                  .mLeast = glm::vec3(),
                  .mMost = glm::vec3(static_cast<float>(across + 2), 1000, static_cast<float>(rows + 2)),
                  .mCellSide = 1.0f,
                  .mCellHeight = 1.0f }
          ) {
        for (std::int32_t column = 0; column < across + 2; ++column) {
            for (std::int32_t row = 0; row < rows + 2; ++row) {
                if (column == 0 || row == 0 || column == across + 1 || row == rows + 1) {
                    addWall(column - 1, row - 1);
                }
            }
        }
    }

    void add(const std::int32_t column, const std::int32_t row, const std::int32_t top, const std::uint8_t area) {
        mBuilder.add(column + 1, row + 1, { .mLower = top - 1, .mUpper = top, .mArea = area }, sClimb);
    }

    void addWall(const std::int32_t column, const std::int32_t row) {
        mBuilder.add(column + 1, row + 1, { .mLower = 0, .mUpper = 900, .mArea = 0 }, sClimb);
    }

    OpenField cut(const std::int32_t groundLeast, const std::int32_t height = 20) const {
        OpenField open;
        openGround(mBuilder.build(), { .mHeight = height, .mClimb = sClimb, .mBorder = mBorder }, open);
        EXPECT_TRUE(cutRegions(open, { .mGroundLeast = groundLeast }));
        return open;
    }

private:
    std::int32_t mBorder;
    SolidBuilder mBuilder;
};

/// Flat ground of the area each figure of `rows` is, with nought for a wall.
Ground makeFlat(const std::span<const std::string_view> rows, const std::int32_t border = 0) {
    const auto across = static_cast<std::int32_t>(rows.front().size());
    Ground ground(across, static_cast<std::int32_t>(rows.size()), border);
    for (std::size_t row = 0; row < rows.size(); ++row) {
        for (std::size_t column = 0; column < rows[row].size(); ++column) {
            const auto area = static_cast<std::uint8_t>(rows[row][column] - '0');
            const auto x = static_cast<std::int32_t>(column);
            const auto y = static_cast<std::int32_t>(row);
            if (area == 0) {
                ground.addWall(x, y);
            } else {
                ground.add(x, y, 10, area);
            }
        }
    }
    return ground;
}

/// One region goes round a hole and into every arm, and another area is another.
TEST(NavRegionsTest, groundOfOneAreaIsOneRegion) {
    constexpr std::string_view rows[] = {
        "1111111", //
        "1001001", //
        "1111111", //
        "0000002", //
        "1112222", //
    };
    const OpenField field = makeFlat(rows).cut(0);
    EXPECT_EQ(field.mLastRegion, 3);
    std::vector<std::uint16_t> expected(17, 1);
    expected.insert(expected.end(), { 2, 3, 3, 3, 2, 2, 2, 2 });
    EXPECT_EQ(field.mRegions, expected);
}

/// An island with less ground than is asked for goes, unless it reaches the border, past which it may be larger.
TEST(NavRegionsTest, aSmallIslandIsDropped) {
    constexpr std::string_view rows[] = {
        "11000000", //
        "11000000", //
        "00000000", //
        "00011000", //
        "00011010", //
        "00000000", //
        "00000000", //
        "00000000", //
    };
    const Ground ground = makeFlat(rows);
    using Regions = std::vector<std::uint16_t>;
    EXPECT_EQ(ground.cut(1).mRegions, (Regions{ 1, 1, 1, 1, 2, 2, 2, 2, 3 }));
    EXPECT_EQ(ground.cut(4).mRegions, (Regions{ 1, 1, 1, 1, 2, 2, 2, 2, 0 }));
    EXPECT_EQ(ground.cut(5).mRegions, Regions(9, 0));

    // The first two columns and rows are the border's: of the first island one place is inside.
    const std::vector<std::uint16_t> bordered = makeFlat(rows, 2).cut(5).mRegions;
    constexpr std::uint16_t border = OpenField::sBorderRegion;
    ASSERT_EQ(bordered.size(), 9u);
    EXPECT_TRUE(std::ranges::all_of(std::span(bordered).first(3), [](const auto region) { return region >= border; }));
    EXPECT_EQ(Regions(bordered.begin() + 3, bordered.end()), (Regions{ 1, 0, 0, 0, 0, 0 }));
}

/// **Small ground that joins larger is kept**: it is an island that is dropped, whatever number of regions make it.
TEST(NavRegionsTest, aSmallRegionBetweenTwoLargerIsKept) {
    constexpr std::string_view rows[] = {
        "1111021111", //
        "1111221111", //
        "1111021111", //
        "0000000000", //
        "1122000000", //
    };
    using Regions = std::vector<std::uint16_t>;
    const OpenField field = makeFlat(rows).cut(5);
    EXPECT_EQ(
        field.mRegions,
        (Regions{ 1, 1, 1, 1, 2, 3, 3, 3, 3, 1, 1, 1, 1, 2, 2, 3, 3, 3, 3, 1, 1, 1, 1, 2, 3, 3, 3, 3, 0, 0, 0, 0 })
    );
    EXPECT_EQ(field.mLastRegion, 3);
}

/// A walker lower than its climb gets onto the floor at 5 from both floors beside it. It gets back to the lower alone,
/// so the higher is joined to neither.
TEST(NavRegionsTest, twoFloorsThatMeetOneBesideThemAreTwoRegions) {
    Ground ground(2, 2);
    for (std::int32_t row = 0; row < 2; ++row) {
        ground.add(0, row, 5, 1);
        ground.add(1, row, 5, 1);
        ground.add(1, row, 10, 1);
    }
    const OpenField field = ground.cut(0, 4);
    ASSERT_TRUE(std::ranges::equal(field.mFloors, std::array{ 5, 5, 10, 5, 5, 10 }));
    EXPECT_EQ(field.mNeighbours[0][2], 1u);
    EXPECT_EQ(field.mNeighbours[1][0], 0u);
    EXPECT_EQ(field.mNeighbours[2][0], OpenField::sNone);
    EXPECT_EQ(field.mRegions, (std::vector<std::uint16_t>{ 1, 1, 2, 1, 1, 2 }));
}

/// **No region lies over itself, and none is of two areas**: a ramp that winds up over its own beginning is cut, and so
/// is ground of steps and bridges at random. Every place has a region where none is too small.
TEST(NavRegionsTest, noRegionLiesOverItself) {
    std::mt19937 random(7);
    const auto draw = [&](const std::int32_t least, const std::int32_t most) {
        return least + static_cast<std::int32_t>(random() % static_cast<std::uint32_t>(most - least + 1));
    };
    std::size_t overlaid = 0;
    for (std::int32_t round = 0; round < 60; ++round) {
        SCOPED_TRACE(round);
        constexpr std::int32_t side = 24;
        Ground ground(side, side);
        for (std::int32_t row = 0; row < side; ++row) {
            for (std::int32_t column = 0; column < side; ++column) {
                // Two turns of a ramp round the middle, 30 up each, with patches of another area and holes.
                const float turn = std::atan2(static_cast<float>(row) - 11.5f, static_cast<float>(column) - 11.5f)
                    / (2 * std::numbers::pi_v<float>)+0.5f;
                for (std::int32_t floor = 0; floor < 3; ++floor) {
                    if (draw(0, 20) != 0) {
                        const auto up = static_cast<std::int32_t>((static_cast<float>(floor) + turn) * 30);
                        ground.add(column, row, 1 + up, static_cast<std::uint8_t>(draw(0, 30) == 0 ? 2 : 1));
                    }
                }
            }
        }
        const OpenField field = ground.cut(0);
        std::vector<std::uint8_t> areas(std::size_t{ field.mLastRegion } + 1);
        for (std::size_t column = 0; column + 1 < field.mColumns.size(); ++column) {
            const auto first = field.mRegions.begin() + field.mColumns[column];
            const auto last = field.mRegions.begin() + field.mColumns[column + 1];
            std::vector<std::uint16_t> here(first, last);
            overlaid += here.size() > 1 ? 1 : 0;
            std::ranges::sort(here);
            EXPECT_EQ(std::ranges::adjacent_find(here), here.end()) << column;
        }
        for (std::size_t place = 0; place < field.getCount(); ++place) {
            const std::uint16_t region = field.mRegions[place];
            ASSERT_NE(region, 0);
            ASSERT_LE(region, field.mLastRegion);
            std::uint8_t& area = areas[region];
            area = area == 0 ? field.mAreas[place] : area;
            EXPECT_EQ(area, field.mAreas[place]);
        }
        EXPECT_EQ(std::ranges::count(areas, 0), 1) << "a number no place has";
    }
    EXPECT_GT(overlaid, 1000u);
}
} // namespace
} // namespace Nav::Tests
