#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>
#include <utility>

#include <gtest/gtest.h>

#include <osg/Vec3f>

#include <components/nav/polygons/contours.hpp>
#include <components/nav/polygons/cornergeometry.hpp>
#include <components/nav/polygons/openfield.hpp>
#include <components/nav/polygons/regions.hpp>
#include <components/nav/polygons/solidbuilder.hpp>

namespace Nav::Tests {
namespace {
/// The outlines of flat ground that is there where `rows` have a `#`, with walls everywhere else.
Contours trace(const std::span<const std::string_view> rows) {
    const auto across = static_cast<std::int32_t>(rows.front().size());
    const auto down = static_cast<std::int32_t>(rows.size());
    // A column of wall all round, as the field's own edge is never open.
    SolidBuilder solid(
        { .mAcross = across + 2,
            .mRows = down + 2,
            .mLeast = osg::Vec3f(),
            .mMost = osg::Vec3f(static_cast<float>(across + 2), 10.0f, static_cast<float>(down + 2)),
            .mCellSide = 1.0f,
            .mCellHeight = 1.0f }
    );
    for (std::int32_t row = -1; row <= down; ++row) {
        for (std::int32_t column = -1; column <= across; ++column) {
            const bool isOpen = row >= 0 && row < down && column >= 0 && column < across
                && rows[static_cast<std::size_t>(row)][static_cast<std::size_t>(column)] == '#';
            const SolidSpan span = isOpen ? SolidSpan{ .mLower = 0, .mUpper = 1, .mArea = 1 }
                                          : SolidSpan{ .mLower = 0, .mUpper = 9, .mArea = 0 };
            solid.add(column + 1, row + 1, span, 1);
        }
    }
    OpenField open = openGround(std::move(solid).finish(), { .mHeight = 3, .mClimb = 1 });
    EXPECT_TRUE(cutRegions(open, { .mBorder = 0, .mGroundLeast = 0, .mJoinedMost = 1000 }));
    return traceContours(open, { .mErrorMost = 1.3f, .mEdgeMost = 0 });
}

/// **What joins a hole to the outline around it crosses neither.** The shortest way from this hole to a corner of the
/// outline crosses the notch on the left.
TEST(NavContoursTest, aHoleIsJoinedAcrossNoEdge) {
    constexpr std::array<std::string_view, 8> rows{
        "################", //
        "################", //
        "######.....#####", //
        "######.....#####", //
        "################", //
        "..........######", //
        ".....###########", //
        ".....###########", //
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
} // namespace
} // namespace Nav::Tests
