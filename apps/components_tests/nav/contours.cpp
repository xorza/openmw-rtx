#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <random>
#include <span>
#include <string_view>
#include <tuple>
#include <vector>

#include <gtest/gtest.h>

#include <glm/vec3.hpp>

#include <components/nav/polygons/contours.hpp>
#include <components/nav/polygons/cornergeometry.hpp>
#include <components/nav/polygons/fulllayers.hpp>
#include <components/nav/polygons/heightdetail.hpp>
#include <components/nav/polygons/openfield.hpp>
#include <components/nav/polygons/polygonmesh.hpp>
#include <components/nav/polygons/regions.hpp>
#include <components/nav/polygons/solidbuilder.hpp>
#include <components/nav/types/voxelcorner.hpp>

namespace Nav::Tests {
namespace {
std::int32_t getTwiceArea(const std::span<const ContourCorner> corners) {
    std::int32_t twiceArea = 0;
    for (std::size_t i = 0; i < corners.size(); ++i) {
        const ContourCorner& next = corners[getNext(i, corners.size())];
        twiceArea += corners[i].mColumn * next.mRow - next.mColumn * corners[i].mRow;
    }
    return std::abs(twiceArea);
}

std::int32_t getTwiceArea(const PolygonMesh& mesh, const std::size_t polygon) {
    std::vector<ContourCorner> corners;
    for (const std::uint16_t corner : mesh.getCorners(polygon)) {
        corners.push_back({ .mColumn = mesh.mVertices[corner].mColumn, .mRow = mesh.mVertices[corner].mRow });
    }
    return getTwiceArea(corners);
}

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
    OpenField open;
    openGround(solid.build(), { .mHeight = 3, .mClimb = 1 }, open);
    EXPECT_TRUE(cutRegions(open, { .mGroundLeast = 0 }));
    return traceContours(open, { .mErrorMost = 1.3f, .mEdgeMost = 0 });
}

TEST(NavContoursTest, completeLayersMatchTheRegionsAndTheirHeightDetail) {
    constexpr std::int32_t across = 47;
    constexpr std::int32_t rows = 39;
    constexpr WalkerShape walker{ .mHeight = 6, .mRadius = 4, .mClimb = 3, .mBorder = 6 };
    OpenField open;
    for (const std::int32_t count : { 1, 29, 3, 2 }) {
        SCOPED_TRACE(count);
        SolidBuilder builder(
            { .mAcross = across,
                .mRows = rows,
                .mBorder = 8,
                .mLeast = glm::vec3(0),
                .mMost = glm::vec3(across, 310, rows),
                .mCellSide = 1.0f,
                .mCellHeight = 1.0f }
        );
        for (std::int32_t row = 0; row < rows; ++row) {
            for (std::int32_t column = 0; column < across; ++column) {
                for (std::int32_t layer = 0; layer < count; ++layer) {
                    const auto lower = 10 + layer * 10 + (column / 3 + row / 2) % 4;
                    builder.add(
                        column, row,
                        { .mLower = lower, .mUpper = lower + 1, .mArea = static_cast<std::uint8_t>(layer + 1) },
                        walker.mClimb
                    );
                }
            }
        }
        // The two outer rows are outside this walker's field. A wider border includes the extra span.
        builder.add(1, 1, { .mLower = 304, .mUpper = 305, .mArea = 0 }, walker.mClimb);
        SolidField solid = builder.build();
        const auto layers = FullLayers::find(solid, walker);
        ASSERT_TRUE(layers);
        WalkerShape expanded = walker;
        ++expanded.mBorder;
        EXPECT_FALSE(FullLayers::find(solid, expanded));
        const Contours direct = traceContours(*layers);
        openGround(solid, walker, open);
        EXPECT_TRUE(open.mRegions.empty());
        EXPECT_TRUE(open.mEdges.empty());
        EXPECT_EQ(open.mLastRegion, 0);
        ASSERT_TRUE(cutRegions(open, { .mGroundLeast = 1000 }));
        const ContourSettings outline{ .mErrorMost = 1.3f, .mEdgeMost = 6 };
        const Contours traced = traceContours(open, outline);
        const Contours retraced = traceContours(open, outline);
        ASSERT_EQ(open.mEdges.size(), open.getCount());
        for (std::size_t i = 0; i < open.getCount(); ++i) {
            const auto region = open.mRegions[i];
            const bool exit = region != 0 && region < OpenField::sBorderRegion
                && std::ranges::any_of(
                    open.mNeighbours[i],
                    [&](const std::uint32_t beside) {
                        return beside != OpenField::sNone && open.mRegions[beside] != region;
                    }
                );
            ASSERT_EQ((open.mEdges[i] & OpenField::sHasExit) != 0, exit) << i;
        }
        EXPECT_EQ(direct.mAcross, traced.mAcross);
        EXPECT_EQ(direct.mRows, traced.mRows);
        EXPECT_EQ(direct.mBorder, traced.mBorder);
        ASSERT_EQ(direct.mContours.size(), traced.mContours.size());
        ASSERT_EQ(traced.mContours.size(), retraced.mContours.size());
        for (std::size_t i = 0; i < direct.mContours.size(); ++i) {
            const auto& a = direct.mContours[i];
            for (const auto& b : { traced.mContours[i], retraced.mContours[i] }) {
                EXPECT_EQ(a.mArea, b.mArea);
                EXPECT_EQ(a.mRegion, b.mRegion);
                EXPECT_EQ(a.mFirst, b.mFirst);
                EXPECT_EQ(a.mCount, b.mCount);
            }
        }
        ASSERT_EQ(direct.mCorners.size(), traced.mCorners.size());
        ASSERT_EQ(traced.mCorners.size(), retraced.mCorners.size());
        for (std::size_t i = 0; i < direct.mCorners.size(); ++i) {
            const auto& a = direct.mCorners[i];
            for (const auto& b : { traced.mCorners[i], retraced.mCorners[i] }) {
                EXPECT_EQ(a.mColumn, b.mColumn);
                EXPECT_EQ(a.mRow, b.mRow);
                EXPECT_EQ(a.mHeight, b.mHeight);
                EXPECT_EQ(a.mOnBorder, b.mOnBorder);
            }
        }
        const auto mesh = buildPolygonMesh(traced, PolygonMesh::sCornersMost);
        ASSERT_TRUE(mesh);
        const DetailSettings settings{
            .mSampleDistance = 3.0f, .mErrorMost = 0.5f, .mEdgeErrorMost = 1.3f, .mClimb = walker.mClimb
        };
        const HeightDetail a = addHeightDetail(*mesh, *layers, settings);
        const HeightDetail b = addHeightDetail(*mesh, open, settings);
        EXPECT_EQ(a.mOrigin, b.mOrigin);
        EXPECT_EQ(a.mMeshes, b.mMeshes);
        EXPECT_EQ(a.mVertices, b.mVertices);
        EXPECT_EQ(a.mTriangles, b.mTriangles);

        WalkerShape wider = walker;
        ++wider.mRadius;
        EXPECT_FALSE(FullLayers::find(solid, wider));
        const auto middle = solid.mColumns[solid.mShape.getColumn(23, 19)];
        if (count > 1) {
            const auto last = middle + static_cast<std::uint32_t>(count - 1);
            --solid.mLower[last];
            EXPECT_FALSE(FullLayers::find(solid, walker));
            ++solid.mLower[last];
        }
        solid.mUpper[middle] += 4;
        EXPECT_FALSE(FullLayers::find(solid, walker));
        solid.mUpper[middle] -= 4;
        solid.mAreas[middle] = 3;
        EXPECT_FALSE(FullLayers::find(solid, walker));
    }
}

TEST(NavContoursTest, longestSharedEdgeWinsAndEqualEdgesKeepTheirOrder) {
    // The diagonal 0–4 has squared length 16. The two left after it, 0–2 and 2–4, both have 2² + 3² = 13.
    const Contours hexagon{ .mAcross = 6,
        .mRows = 6,
        .mContours = { { .mRegion = 1, .mArea = 1, .mCount = 6 } },
        .mCorners = { { 1, 1, 2 }, { 1, 1, 4 }, { 3, 1, 5 }, { 5, 1, 4 }, { 5, 1, 2 }, { 3, 1, 1 } } };
    const auto four = buildPolygonMesh(hexagon, 4);
    ASSERT_TRUE(four.has_value());
    ASSERT_EQ(four->getPolygonCount(), 3u);
    EXPECT_TRUE(std::ranges::equal(four->getCorners(2), std::array<std::uint16_t, 4>{ 0, 2, 4, 5 }));

    const auto five = buildPolygonMesh(hexagon, 5);
    ASSERT_TRUE(five.has_value());
    ASSERT_EQ(five->getPolygonCount(), 2u);
    EXPECT_TRUE(std::ranges::equal(five->getCorners(0), std::array<std::uint16_t, 5>{ 0, 1, 2, 4, 5 }));
    EXPECT_TRUE(std::ranges::equal(five->getCorners(1), std::array<std::uint16_t, 3>{ 2, 3, 4 }));

    const auto six = buildPolygonMesh(hexagon, 6);
    ASSERT_TRUE(six.has_value());
    ASSERT_EQ(six->getPolygonCount(), 1u);
    EXPECT_TRUE(std::ranges::equal(six->getCorners(0), std::array<std::uint16_t, 6>{ 4, 5, 0, 1, 2, 3 }));
}

TEST(NavContoursTest, heightDetailTakesTheFirstOfEquallyHighSamples) {
    // An eight by eight square with two columns of border. The nine interior samples are three voxels
    // above the corners. Lower the winner each time, through two full groups of four and the last sample.
    SolidBuilder builder(
        { .mAcross = 12,
            .mRows = 12,
            .mBorder = 2,
            .mLeast = glm::vec3(-2, -1, -2),
            .mMost = glm::vec3(10, 8, 10),
            .mCellSide = 1.0f,
            .mCellHeight = 1.0f }
    );
    const auto sampled = [](const std::int32_t i) { return i == 4 || i == 6 || i == 8; };
    for (std::int32_t row = 0; row < 12; ++row) {
        for (std::int32_t column = 0; column < 12; ++column) {
            const std::int32_t height = sampled(row) && sampled(column) ? 4 : 1;
            builder.add(column, row, { .mLower = 0, .mUpper = height, .mArea = 1 }, 3);
        }
    }
    SolidField solid = builder.build();
    constexpr WalkerShape walker{ .mHeight = 5, .mClimb = 3, .mBorder = 2 };
    {
        const auto layers = FullLayers::find(solid, walker);
        ASSERT_TRUE(layers);
        const auto mesh = buildPolygonMesh(traceContours(*layers), PolygonMesh::sCornersMost);
        ASSERT_TRUE(mesh);
        // Recutting after each of the four high corners leaves two interior triangles and
        // eight around them. Only the first four have a side on the original square.
        const auto detail = addHeightDetail(*mesh, *layers, { .mSampleDistance = 2, .mErrorMost = 0.9f });
        EXPECT_EQ(detail.mMeshes, (std::vector<std::array<std::uint8_t, 2>>{ { 4, 10 } }));
        EXPECT_EQ(detail.mVertices.size(), 4 * 3u);
        EXPECT_EQ(
            detail.mTriangles,
            (std::vector<std::uint8_t>{ 3, 0, 6, 1, 2, 3, 4, 1, 0, 1, 5, 1, 2, 4, 7, 0, 1, 2, 5, 1, 4, 3, 6, 0, 0, 5, 6,
                0, 6, 5, 7, 0, 4, 6, 7, 0, 5, 2, 7, 0 })
        );
    }
    for (const std::int32_t row : { 2, 4, 6 }) {
        for (const std::int32_t column : { 2, 4, 6 }) {
            SCOPED_TRACE(row);
            SCOPED_TRACE(column);
            const auto layers = FullLayers::find(solid, walker);
            ASSERT_TRUE(layers);
            const auto mesh = buildPolygonMesh(traceContours(*layers), PolygonMesh::sCornersMost);
            ASSERT_TRUE(mesh);
            const HeightDetail detail = addHeightDetail(*mesh, *layers, { .mSampleDistance = 2, .mErrorMost = 2.5f });
            // One peak splits the square into four triangles. Its jitter is at most a tenth of a voxel.
            EXPECT_EQ(detail.mMeshes, (std::vector<std::array<std::uint8_t, 2>>{ { 1, 4 } }));
            ASSERT_EQ(detail.mVertices.size(), 3u);
            EXPECT_EQ(std::lround(detail.mVertices[0]), column);
            EXPECT_EQ(detail.mVertices[1], 4.0f);
            EXPECT_EQ(std::lround(detail.mVertices[2]), row);
            solid.mUpper[solid.mColumns[solid.mShape.getColumn(column + 2, row + 2)]] = 1;
        }
    }
}

/// **A sample with no ground near it is no height.** The polygon covers twenty columns a side, and of its ground only
/// the first four by four are there, with one column three voxels up.
TEST(NavContoursTest, heightDetailTakesNoHeightWhereNoGroundIsNear) {
    const auto openWith = [](const std::int32_t ground) {
        SolidBuilder builder(
            { .mAcross = 24,
                .mRows = 24,
                .mBorder = 2,
                .mLeast = glm::vec3(-2, -1, -2),
                .mMost = glm::vec3(22, 8, 22),
                .mCellSide = 1.0f,
                .mCellHeight = 1.0f }
        );
        for (std::int32_t row = 0; row < ground; ++row) {
            for (std::int32_t column = 0; column < ground; ++column) {
                const std::int32_t height = row == 2 && column == 2 ? 4 : 1;
                builder.add(column + 2, row + 2, { .mLower = 0, .mUpper = height, .mArea = 1 }, 3);
            }
        }
        OpenField open;
        openGround(builder.build(), { .mHeight = 5, .mClimb = 3 }, open);
        EXPECT_TRUE(cutRegions(open, { .mGroundLeast = 0 }));
        return open;
    };
    OpenField whole = openWith(20);
    const auto mesh
        = buildPolygonMesh(traceContours(whole, { .mErrorMost = 1.3f, .mEdgeMost = 0 }), PolygonMesh::sCornersMost);
    ASSERT_TRUE(mesh);
    ASSERT_EQ(mesh->getPolygonCount(), 1u);
    OpenField part = openWith(4);
    std::ignore = traceContours(part, { .mErrorMost = 1.3f, .mEdgeMost = 0 });
    const HeightDetail detail = addHeightDetail(*mesh, part, { .mSampleDistance = 2, .mErrorMost = 1 });
    EXPECT_EQ(detail.mMeshes, (std::vector<std::array<std::uint8_t, 2>>{ { 1, 4 } }));
    ASSERT_EQ(detail.mVertices.size(), 3u);
    EXPECT_EQ(std::lround(detail.mVertices[0]), 2);
    EXPECT_EQ(detail.mVertices[1], 4.0f);
    EXPECT_EQ(std::lround(detail.mVertices[2]), 2);
}

/// **An edge keeps to the polygon's own floor beside a ledge.** Columns under the middle of the first edge are raised,
/// for a walker that steps up three voxels.
TEST(NavContoursTest, heightDetailTakesNoHeightAcrossALedge) {
    struct Raised {
        std::int32_t mColumn;
        std::int32_t mRow;
        std::int32_t mBy;
    };

    struct Case {
        std::string_view mName;
        std::vector<Raised> mRaised;
        float mEdgeErrorMost;
        float mHighest;
    };

    std::vector<Raised> block;
    for (std::int32_t row = 0; row < 3; ++row) {
        for (std::int32_t column = 8; column < 13; ++column) {
            block.push_back({ .mColumn = column, .mRow = row, .mBy = 9 });
        }
    }
    const std::array<Case, 5> cases{ {
        { "a step is the same floor", { { 10, 1, 3 } }, 1.3f, 4 },
        { "more than a step is another", { { 10, 1, 4 } }, 1.3f, 1 },
        { "two steps one after the other are walked up", { { 9, 1, 3 }, { 10, 1, 6 } }, 1.3f, 7 },
        { "the polygon's floor is two columns away", block, 1.3f, 1 },
        { "and out of reach of an edge that errs by one", block, 1.0f, 10 },
    } };
    for (const Case& one : cases) {
        SCOPED_TRACE(one.mName);
        SolidBuilder builder(
            { .mAcross = 24,
                .mRows = 24,
                .mBorder = 2,
                .mLeast = glm::vec3(-2, -1, -2),
                .mMost = glm::vec3(22, 12, 22),
                .mCellSide = 1.0f,
                .mCellHeight = 1.0f }
        );
        for (std::int32_t row = 2; row < 22; ++row) {
            for (std::int32_t column = 2; column < 22; ++column) {
                builder.add(column, row, { .mLower = 0, .mUpper = 1, .mArea = 1 }, 3);
            }
        }
        OpenField open;
        openGround(builder.build(), { .mHeight = 5, .mClimb = 3 }, open);
        ASSERT_TRUE(cutRegions(open, { .mGroundLeast = 0 }));
        const auto mesh
            = buildPolygonMesh(traceContours(open, { .mErrorMost = 1.3f, .mEdgeMost = 0 }), PolygonMesh::sCornersMost);
        ASSERT_TRUE(mesh);
        ASSERT_EQ(mesh->getPolygonCount(), 1u);
        // The ground at the rim is no walker's, so the edge goes from 1 to 19, and the second of its four parts ends at
        // 10. Inside, the nearest samples are in row 6.
        for (const Raised& raised : one.mRaised) {
            open.mFloors[open.mColumns[open.mShape.getColumn(raised.mColumn, raised.mRow)]] += raised.mBy;
        }
        const HeightDetail detail = addHeightDetail(
            *mesh, open, { .mSampleDistance = 6, .mErrorMost = 1, .mEdgeErrorMost = one.mEdgeErrorMost, .mClimb = 3 }
        );
        float highest = 1;
        for (std::size_t i = 1; i < detail.mVertices.size(); i += 3) {
            highest = std::max(highest, detail.mVertices[i]);
        }
        EXPECT_EQ(highest, one.mHighest);
        EXPECT_EQ(detail.mVertices.empty(), one.mHighest == 1);
    }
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

/// **A hole stays one when what is left of it has no area.** Each column of the other area is a region of its own, and
/// the corners where they touch are kept: a line there and back. It is no outline for the hole on the right to join.
TEST(NavContoursTest, aHoleWithNoAreaLeftIsNoOutline) {
    constexpr std::array<std::string_view, 12> rows{
        "111111111111", //
        "121111111111", //
        "112111111111", //
        "111211111111", //
        "111121111111", //
        "111112111111", //
        "111111111111", //
        "1111111...11", //
        "1111111...11", //
        "1111111...11", //
        "1111111...11", //
        "111111111111", //
    };
    const Contours contours = trace(rows);
    std::vector<std::int32_t> areas;
    for (const Contour& contour : contours.mContours) {
        if (contour.mCount != 0) {
            areas.push_back(getTwiceArea(contours.getCorners(contour)) / 2);
        }
    }
    // The ground's 12 by 12, less the hole's 3 by 4.
    EXPECT_EQ(areas, std::vector<std::int32_t>{ 132 });
}

/// **An outline does not run out along a line and back.** The same touching columns, from the field's edge in.
TEST(NavContoursTest, aStretchWithNoAreaIsLeftOut) {
    constexpr std::array<std::string_view, 8> rows{
        "2...1111", //
        ".2..1111", //
        "112.1111", //
        "11121111", //
        "11112111", //
        "11111211", //
        "11111111", //
        "11111111", //
    };
    const Contours contours = trace(rows);
    for (const Contour& contour : contours.mContours) {
        const auto corners = contours.getCorners(contour);
        for (std::size_t i = 0; i < corners.size(); ++i) {
            EXPECT_FALSE(isSamePlace(corners[getPrevious(i, corners.size())], corners[getNext(i, corners.size())]))
                << corners[i].mColumn << "," << corners[i].mRow;
        }
    }
}

/// **The polygons cover what the outline holds, each part once.** The corner this hole is joined at stands twice in the
/// outline, and a cut that reaches the wrong one of the two lies over the hole.
TEST(NavContoursTest, aCornerAHoleIsJoinedAtIsReachedFromItsOwnSide) {
    constexpr std::array<std::string_view, 14> rows{
        "11111111111111", //
        "11111111111111", //
        "11111111111111", //
        "11111111111111", //
        "11111111111111", //
        "11111111111111", //
        "11111111111111", //
        "11111111111111", //
        "111111111.1111", //
        "111111111.1111", //
        "111111111.1111", //
        "111111111....1", //
        "111111111....1", //
        "11111111111111", //
    };
    const Contours contours = trace(rows);
    ASSERT_EQ(std::ranges::count_if(contours.mContours, [](const Contour& contour) { return contour.mCount != 0; }), 1);
    const auto mesh = buildPolygonMesh(contours, PolygonMesh::sCornersMost);
    ASSERT_TRUE(mesh);
    std::int32_t twiceArea = 0;
    for (std::size_t polygon = 0; polygon < mesh->getPolygonCount(); ++polygon) {
        twiceArea += getTwiceArea(*mesh, polygon);
    }
    // 14 by 14, less the 10 that are left of the hole's 11 columns, twice.
    EXPECT_EQ(twiceArea, 2 * (196 - 10));
}

/// **The detail covers its polygon, each part once.** On each of these grounds four samples lie so near one circle that
/// two edges chose the two diagonals between them, and the triangles of both were kept.
TEST(NavContoursTest, heightDetailHasNoTriangleOverAnother) {
    struct Case {
        std::uint32_t mSeed;
        std::int32_t mStep;
    };

    constexpr std::int32_t side = 48;
    constexpr std::array<Case, 6> cases{ { { 73, 10 }, { 674, 9 }, { 728, 9 }, { 1727, 11 }, { 2414, 8 },
        { 2522, 4 } } };
    for (const auto& [seed, step] : cases) {
        SCOPED_TRACE(seed);
        std::mt19937 random(seed);
        ASSERT_EQ(static_cast<std::int32_t>(4 + random() % 8), step);
        // Squares `step` wide, each up to five higher than the lowest, in a wall.
        std::vector<std::int32_t> heights(400);
        std::ranges::generate(heights, [&] { return static_cast<std::int32_t>(10 + random() % 6); });
        SolidBuilder builder(
            { .mAcross = side + 2,
                .mRows = side + 2,
                .mLeast = glm::vec3(),
                .mMost = glm::vec3(side + 2, 60, side + 2),
                .mCellSide = 1.0f,
                .mCellHeight = 1.0f }
        );
        for (std::int32_t row = -1; row <= side; ++row) {
            for (std::int32_t column = -1; column <= side; ++column) {
                const bool isInside = row >= 0 && row < side && column >= 0 && column < side;
                const std::int32_t height = isInside
                    ? heights[static_cast<std::size_t>(row / step) * 14 + static_cast<std::size_t>(column / step)]
                    : 50;
                const auto area = static_cast<std::uint8_t>(isInside ? 1 : 0);
                builder.add(column + 1, row + 1, { .mLower = 0, .mUpper = height, .mArea = area }, 5);
            }
        }
        OpenField open;
        openGround(builder.build(), { .mHeight = 20, .mClimb = 5 }, open);
        ASSERT_TRUE(cutRegions(open, { .mGroundLeast = 0 }));
        const auto mesh
            = buildPolygonMesh(traceContours(open, { .mErrorMost = 1.3f, .mEdgeMost = 0 }), PolygonMesh::sCornersMost);
        ASSERT_TRUE(mesh);
        ASSERT_EQ(mesh->getPolygonCount(), 1u);
        const HeightDetail detail = addHeightDetail(*mesh, open, { .mSampleDistance = 6, .mErrorMost = 1 });

        std::vector<glm::vec3> vertices;
        for (const std::uint16_t corner : mesh->getCorners(0)) {
            const VoxelCorner& vertex = mesh->mVertices[corner];
            vertices.push_back(glm::vec3(vertex.mColumn, vertex.mHeight, vertex.mRow) + detail.mOrigin);
        }
        for (std::size_t i = 0; i < detail.mVertices.size(); i += 3) {
            vertices.emplace_back(detail.mVertices[i], detail.mVertices[i + 1], detail.mVertices[i + 2]);
        }
        float twiceArea = 0.0f;
        for (std::size_t i = 0; i < detail.mTriangles.size(); i += 4) {
            const glm::vec3 a = vertices[detail.mTriangles[i]];
            const glm::vec3 b = vertices[detail.mTriangles[i + 1]] - a;
            const glm::vec3 c = vertices[detail.mTriangles[i + 2]] - a;
            twiceArea += std::abs(b.x * c.z - c.x * b.z);
        }
        // Within the rounding of some 80 triangles of this size. The least overlap here was 36.
        EXPECT_NEAR(twiceArea, 2 * side * side, 0.01f);
    }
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
