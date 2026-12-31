#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>
#include <utility>

#include <gtest/gtest.h>

#include <glm/vec3.hpp>

#include <components/nav/polygons/contours.hpp>
#include <components/nav/polygons/cornergeometry.hpp>
#include <components/nav/polygons/openfield.hpp>
#include <components/nav/polygons/regions.hpp>
#include <components/nav/polygons/solidbuilder.hpp>

namespace Nav::Tests {
namespace {
/// The outlines of flat ground of the area each figure of `rows` is, with a wall for a `.` and all round.
Contours trace(const std::span<const std::string_view> rows) {
    const auto across = static_cast<std::int32_t>(rows.front().size());
    const auto down = static_cast<std::int32_t>(rows.size());
    // A column of wall all round, as the field's own edge is never open.
    SolidBuilder solid(
        { .mAcross = across + 2,
            .mRows = down + 2,
            .mLeast = glm::vec3(),
            .mMost = glm::vec3(static_cast<float>(across + 2), 10.0f, static_cast<float>(down + 2)),
            .mCellSide = 1.0f,
            .mCellHeight = 1.0f }
    );
    for (std::int32_t row = -1; row <= down; ++row) {
        for (std::int32_t column = -1; column <= across; ++column) {
            const bool isInside = row >= 0 && row < down && column >= 0 && column < across;
            const char figure = isInside ? rows[static_cast<std::size_t>(row)][static_cast<std::size_t>(column)] : '.';
            const SolidSpan span = figure == '.'
                ? SolidSpan{ .mLower = 0, .mUpper = 9, .mArea = 0 }
                : SolidSpan{ .mLower = 0, .mUpper = 1, .mArea = static_cast<std::uint8_t>(figure - '0') };
            solid.add(column + 1, row + 1, span, 1);
        }
    }
    OpenField open = openGround(std::move(solid).finish(), { .mHeight = 3, .mClimb = 1 });
    EXPECT_TRUE(cutRegions(open, { .mGroundLeast = 0 }));
    return traceContours(open, { .mErrorMost = 1.3f, .mEdgeMost = 0 });
}

/// **What joins a hole to the outline around it crosses neither.** The shortest way from this hole to a corner of the
/// outline crosses the notch on the left.
TEST(NavContoursTest, aHoleIsJoinedAcrossNoEdge) {
    constexpr std::array<std::string_view, 8> rows{
        "1111111111111111", //
        "1111111111111111", //
        "111111.....11111", //
        "111111.....11111", //
        "1111111111111111", //
        "..........111111", //
        ".....11111111111", //
        ".....11111111111", //
    };
    const Contours contours = trace(rows);
    std::size_t outlines = 0;
    for (const Contour& contour : contours.mContours) {
        const auto corners = contours.getCorners(contour);
        outlines += corners.empty() ? 0 : 1;
        for (std::size_t i = 0; i < corners.size(); ++i) {
            for (std::size_t j = i + 1; j < corners.size(); ++j) {
                EXPECT_FALSE(crosses(
                    corners[i], corners[getNext(i, corners.size())], corners[j], corners[getNext(j, corners.size())]
                )) << i
                   << " and " << j;
            }
        }
    }
    EXPECT_EQ(outlines, 1u) << "the hole is part of the outline";
}

/// **Two regions draw the edge between them alike**, or no polygon of the one is joined to one of the other. Here a
/// third, of one column, but touches the second at a corner: only the first's edge goes round it.
TEST(NavContoursTest, aCornerWhereAThirdRegionTouchesIsOfEach) {
    constexpr std::array<std::string_view, 14> rows{
        "11111111111112222222", //
        "11111111111222222222", //
        "11111111122222222222", //
        "11111112222222222222", //
        "11111122222222222222", //
        "11112222222222222222", //
        "11122222222222222222", //
        "11112222222222222222", //
        "11131222222222222222", //
        "11111122222222222222", //
        "11111122222222222222", //
        "11111112222222222222", //
        "11111112222222222222", //
        "11111111222222222222", //
    };
    const Contours contours = trace(rows);
    ASSERT_EQ(contours.mContours.size(), 2u) << "one column is no outline";
    const auto findEdge = [](const std::span<const ContourCorner> corners, const auto& from, const auto& to) {
        for (std::size_t i = 0; i < corners.size(); ++i) {
            if (isSamePlace(corners[i], from) && isSamePlace(corners[getNext(i, corners.size())], to)) {
                return true;
            }
        }
        return false;
    };
    const auto first = contours.getCorners(contours.mContours[0]);
    const auto second = contours.getCorners(contours.mContours[1]);
    std::size_t common = 0;
    for (std::size_t i = 0; i < second.size(); ++i) {
        const ContourCorner& from = second[i];
        const ContourCorner& to = second[getNext(i, second.size())];
        // The second's own sides are the field's, a column of wall in.
        const bool isOwn = (from.mColumn == 21 && to.mColumn == 21) || (from.mRow == to.mRow);
        if (!isOwn) {
            ++common;
            EXPECT_TRUE(findEdge(first, to, from))
                << from.mColumn << "," << from.mRow << " to " << to.mColumn << "," << to.mRow;
        }
    }
    EXPECT_GE(common, 3u);
}
} // namespace
} // namespace Nav::Tests
