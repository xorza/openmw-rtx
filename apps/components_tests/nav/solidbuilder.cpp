#include <array>
#include <cstddef>
#include <cstdint>
#include <tuple>
#include <utility>
#include <vector>

#include <gtest/gtest.h>

#include <glm/vec3.hpp>

#include <components/nav/polygons/rasterize.hpp>
#include <components/nav/polygons/solidbuilder.hpp>
#include <components/nav/polygons/solidfield.hpp>
#include <components/nav/polygons/solidoverlay.hpp>
#include <components/testing/allocations.hpp>

namespace Nav::Tests {
namespace {
constexpr std::int32_t sClimb = 5;
constexpr std::uint8_t sShut = 0;
constexpr std::uint8_t sWater = 1;
constexpr std::uint8_t sGround = 4;

/// Voxels of one unit, `up` of them up.
SolidBuilder makeBuilder(const std::int32_t across, const std::int32_t rows, const std::int32_t up) {
    return SolidBuilder(
        { .mAcross = across,
            .mRows = rows,
            .mLeast = glm::vec3(),
            .mMost = glm::vec3(static_cast<float>(across), static_cast<float>(up), static_cast<float>(rows)),
            .mCellSide = 1.0f,
            .mCellHeight = 1.0f }
    );
}

/// The lower end, the upper one and the area of each span of a column.
using Spans = std::vector<std::tuple<std::int32_t, std::int32_t, std::int32_t>>;

Spans getSpans(const SolidField& field, const std::size_t column) {
    Spans spans;
    for (std::size_t place = field.mColumns[column]; place < field.mColumns[column + 1]; ++place) {
        spans.emplace_back(field.mLower[place], field.mUpper[place], field.mAreas[place]);
    }
    return spans;
}

/// Spans that touch are one, which walks as the greatest area whose top is within the climb of its own.
TEST(NavSolidBuilderTest, spansThatTouchAreOne) {
    SolidBuilder builder = makeBuilder(2, 1, 100);
    EXPECT_EQ(builder.build().getCount(), 0u);
    const auto add = [&](const std::int32_t lower, const std::int32_t upper, const std::uint8_t area) {
        builder.add(1, 0, { .mLower = lower, .mUpper = upper, .mArea = area }, sClimb);
        return getSpans(builder.build(), 1);
    };
    EXPECT_EQ(add(10, 12, sGround), (Spans{ { 10, 12, sGround } }));
    EXPECT_EQ(add(20, 22, sWater), (Spans{ { 10, 12, sGround }, { 20, 22, sWater } }));
    EXPECT_EQ(add(13, 15, sWater), (Spans{ { 10, 12, sGround }, { 13, 15, sWater }, { 20, 22, sWater } }));
    // 17 is 5 over the first's top, and 2 over the second's.
    EXPECT_EQ(add(12, 17, sShut), (Spans{ { 10, 17, sGround }, { 20, 22, sWater } }));
    // 23 is 6 over it.
    EXPECT_EQ(add(17, 23, sShut), (Spans{ { 10, 23, sWater } }));
    EXPECT_EQ(add(0, 1, sGround), (Spans{ { 0, 1, sGround }, { 10, 23, sWater } }));
    EXPECT_EQ(getSpans(builder.build(), 0), Spans());
    const auto partial = builder.getFloors();
    EXPECT_EQ(partial.mStarts, (std::vector<std::uint16_t>{ 0, 1 }));
    EXPECT_FALSE(partial.mComplete);

    // The bridge reaches five above the ground. Raising its top to 16 first would lose that ground.
    builder.add(0, 0, { .mLower = 1, .mUpper = 4, .mArea = sGround }, sClimb);
    builder.add(0, 0, { .mLower = 9, .mUpper = 16, .mArea = sWater }, sClimb);
    builder.add(0, 0, { .mLower = 4, .mUpper = 9, .mArea = sShut }, sClimb);
    const auto complete = builder.getFloors();
    EXPECT_EQ(complete.mStarts, (std::vector<std::uint16_t>{ 2, 1 }));
    EXPECT_TRUE(complete.mComplete);
    const SolidField field = builder.build();
    EXPECT_EQ(getSpans(field, 0), (Spans{ { 1, 16, sGround } }));

    // The bridge freed a link. The next field can use the storage, but has no links yet.
    const auto refill = [&] {
        builder.reset(field.mShape);
        builder.add(1, 0, { .mLower = 4, .mUpper = 5, .mArea = sGround }, sClimb);
        builder.add(1, 0, { .mLower = 8, .mUpper = 9, .mArea = sWater }, sClimb);
    };
    EXPECT_EQ(TestingOpenMW::allocationsIn(refill), 0u);
    const SolidField next = builder.build();
    EXPECT_EQ(next.getCount(), 2u);
    EXPECT_EQ(getSpans(next, 0), Spans());
    EXPECT_EQ(getSpans(next, 1), (Spans{ { 4, 5, sGround }, { 8, 9, sWater } }));
    EXPECT_EQ(getSpans(field, 0), (Spans{ { 1, 16, sGround } }));
}

/// A face at the last voxel that is counted is filled as one under it is.
TEST(NavSolidBuilderTest, aFaceAtTheTopOfTheFieldIsFilled) {
    constexpr std::int32_t most = SolidField::sHeightMost;
    const auto top = static_cast<float>(most);
    const std::array<std::int32_t, 3> indices{ 0, 1, 2 };
    const std::array areas{ sGround };
    SolidBuilder highest = makeBuilder(2, 1, most);
    highest.add(0, 0, { .mLower = most - 1, .mUpper = most, .mArea = sGround }, sClimb);
    const auto floors = highest.getFloors();
    EXPECT_EQ(floors.mStarts, (std::vector<std::uint16_t>{ most, 0 }));
    EXPECT_FALSE(floors.mComplete);
    for (const float height : { top - 0.5f, top }) {
        SCOPED_TRACE(height);
        SolidBuilder builder = makeBuilder(4, 4, most);
        for (const float at : { 50.5f, height }) {
            const std::array corners{ glm::vec3(0, at, 0), glm::vec3(0, at, 8), glm::vec3(8, at, 0) };
            rasterize({ .mCorners = corners, .mIndices = indices, .mAreas = areas }, sClimb, builder);
        }
        EXPECT_EQ(getSpans(builder.build(), 5), (Spans{ { 50, 51, sGround }, { most - 1, most, sGround } }));
    }
}

TEST(NavSolidBuilderTest, trianglesCanExtendPastTheLastRepresentableRowAndColumn) {
    constexpr float side = 0x1p-11f;
    constexpr float far = 0x1p20f;
    const std::array<std::int32_t, 3> indices{ 0, 1, 2 };
    const std::array areas{ sGround };
    // Even the shorter leg spans twice the field. The other spans 2^31 cells.
    for (const auto [x, z] : { std::pair{ far, 8 * side }, { 8 * side, far }, { far, far } }) {
        SolidBuilder builder(
            { .mAcross = 4,
                .mRows = 4,
                .mLeast = glm::vec3(),
                .mMost = glm::vec3(4 * side, 10, 4 * side),
                .mCellSide = side,
                .mCellHeight = 1.0f }
        );
        const std::array corners{ glm::vec3(0, 3, 0), glm::vec3(0, 3, z), glm::vec3(x, 3, 0) };
        rasterize({ .mCorners = corners, .mIndices = indices, .mAreas = areas }, sClimb, builder);
        const SolidField field = builder.build();
        ASSERT_EQ(field.getCount(), 16u) << x << ", " << z;
        for (std::size_t i = 0; i < 16; ++i) {
            EXPECT_EQ(getSpans(field, i), (Spans{ { 3, 4, sGround } })) << i;
        }
    }
}

TEST(NavSolidBuilderTest, longRowsPreserveTheLastColumnAtAndPastAGridLine) {
    // y = x + 1/2 crosses two voxels per column, in either winding. The two long sides cross the left edge.
    const std::array corners{ glm::vec3(-4, -3.5f, 0), glm::vec3(-4, -3.5f, 32), glm::vec3(60, 60.5f, 0) };
    // A face a quarter column further right covers one more column along the diagonal.
    // Both the flat face and the shallow slope stay within voxel 60.
    const std::array flat{ glm::vec3(-3.75f, 60, 0), glm::vec3(-3.75f, 60, 32), glm::vec3(60.25f, 60, 0) };
    const std::array shallow{ flat[0], glm::vec3(-3.75f, 60.25f, 32), glm::vec3(60.25f, 60.75f, 0) };
    const std::array areas{ sGround };
    for (const auto& indices : { std::array<std::int32_t, 3>{ 0, 1, 2 }, { 2, 1, 0 }, { 1, 2, 0 } }) {
        SolidBuilder builder = makeBuilder(54, 24, 64);
        rasterize({ .mCorners = corners, .mIndices = indices, .mAreas = areas }, sClimb, builder);
        SolidBuilder second = builder;
        rasterize({ .mCorners = flat, .mIndices = indices, .mAreas = areas }, sClimb, builder);
        rasterize({ .mCorners = shallow, .mIndices = indices, .mAreas = areas }, sClimb, second);
        const SolidField field = builder.build();
        const SolidField sloped = second.build();
        EXPECT_EQ(sloped.mColumns, field.mColumns);
        EXPECT_EQ(sloped.mLower, field.mLower);
        EXPECT_EQ(sloped.mUpper, field.mUpper);
        EXPECT_EQ(sloped.mAreas, field.mAreas);
        for (std::int32_t row = 0; row < 24; ++row) {
            for (std::int32_t x = 0; x < 54; ++x) {
                Spans expected;
                if (x + 2 * row < 60) {
                    expected.emplace_back(x, x + 2, sGround);
                }
                if (x + 2 * row <= 60) {
                    expected.emplace_back(60, 61, sGround);
                }
                EXPECT_EQ(getSpans(field, field.mShape.getColumn(x, row)), expected) << x << ", " << row;
            }
        }
    }
}

TEST(NavSolidBuilderTest, aRowCanMoveAllItsTopsOrNone) {
    SolidBuilder builder = makeBuilder(4, 2, 32);
    const SolidSpan next{ .mLower = 10, .mUpper = 11, .mArea = sWater };
    for (std::int32_t row = 0; row < 2; ++row) {
        for (std::int32_t column = 0; column < 4; ++column) {
            if (row == 1 && column == 3) {
                EXPECT_FALSE(builder.tryAddRow(row, 0, 4, next));
            }
            builder.add(column, row, { .mLower = 2, .mUpper = 3, .mArea = sGround }, sClimb);
        }
    }
    EXPECT_TRUE(builder.getFloors().mComplete);
    ASSERT_TRUE(builder.tryAddRow(0, 0, 4, next));
    ASSERT_TRUE(builder.tryAddRow(1, 0, 4, next));
    // A third floor outgrows the original pool. An adjacent span would have to merge.
    EXPECT_FALSE(builder.tryAddRow(1, 1, 3, { .mLower = 11, .mUpper = 12, .mArea = sGround }));
    ASSERT_TRUE(builder.tryAddRow(1, 1, 3, { .mLower = 15, .mUpper = 16, .mArea = sGround }));
    const SolidField field = builder.build();
    for (std::size_t column = 0; column < 8; ++column) {
        Spans expected{ { 2, 3, sGround }, { 10, 11, sWater } };
        if (column == 5 || column == 6) {
            expected.emplace_back(15, 16, sGround);
        }
        EXPECT_EQ(getSpans(field, column), expected);
    }
}

TEST(NavSolidBuilderTest, overlayMatchesAddingSpansInOrder) {
    constexpr std::int32_t across = 100;
    constexpr std::int32_t rows = 60;
    constexpr std::int32_t up = 20000;
    SolidBuilder first = makeBuilder(across, rows, up);
    for (std::int32_t column = 0; column < across * rows; ++column) {
        for (std::int32_t i = 0; i < column % 5; ++i) {
            const std::int32_t lower = i * 2700 + column % 7;
            first.add(
                column % across, column / across,
                { .mLower = lower, .mUpper = lower + 60, .mArea = i % 2 == 0 ? sGround : sShut }, sClimb
            );
        }
    }
    const SolidField from = first.build();
    EXPECT_EQ(getSpans(from, 0).size(), 0u);
    EXPECT_EQ(getSpans(from, 9).size(), 4u);

    // Column 34 has four spans and the largest offset of six.
    constexpr std::int32_t highest = 3 * 2700 + 6 + 60;
    const std::size_t coveredCount = from.getCount() + across * rows;
    SolidOverlay covered(from, from.mShape, 0, coveredCount);
    EXPECT_FALSE(covered.tryCover({ .mLower = highest, .mUpper = highest + 1, .mArea = sWater }));
    const SolidSpan above{ .mLower = highest + 1, .mUpper = highest + 2, .mArea = sWater };
    ASSERT_TRUE(covered.tryCover(above));
    SolidOverlay columnByColumn(from, from.mShape, 0, coveredCount);
    for (std::int32_t column = 0; column < across * rows; ++column) {
        columnByColumn.appendColumn(above, sClimb);
    }
    const SolidField sheet = std::move(covered).finish();
    const SolidField individual = std::move(columnByColumn).finish();
    EXPECT_EQ(sheet.mColumns, individual.mColumns);
    EXPECT_EQ(sheet.mLower, individual.mLower);
    EXPECT_EQ(sheet.mUpper, individual.mUpper);
    EXPECT_EQ(sheet.mAreas, individual.mAreas);

    for (const std::int32_t raised : { 0, 50, 8191 }) {
        SCOPED_TRACE(raised);
        SolidBuilder added = makeBuilder(across, rows, up);
        // Insertion below, between and above floors, touching one and bridging two under a third.
        const std::array overlays{ SolidSpan{ .mLower = 2700, .mUpper = 2701, .mArea = sWater },
            SolidSpan{ .mLower = 19000, .mUpper = 19001, .mArea = sWater },
            SolidSpan{ .mLower = raised + 55, .mUpper = raised + 2708, .mArea = sShut },
            SolidSpan{ .mLower = raised + 2706, .mUpper = raised + 2708, .mArea = sGround } };
        const std::size_t capacity = from.getCount() + overlays.size() * across * rows;
        SolidOverlay put(from, added.getShape(), raised, capacity);
        SolidOverlay merged(from, added.getShape(), raised, capacity);
        for (std::int32_t column = 0; column < across * rows; ++column) {
            for (const auto& [lower, upper, area] : getSpans(from, static_cast<std::size_t>(column))) {
                const SolidSpan span{
                    .mLower = lower + raised, .mUpper = upper + raised, .mArea = static_cast<std::uint8_t>(area)
                };
                added.add(column % across, column / across, span, sClimb);
            }
            put.appendColumn();
            for (std::size_t i = 0; i < overlays.size(); ++i) {
                const SolidSpan& overlay = overlays[(i + static_cast<std::size_t>(column)) % overlays.size()];
                added.add(column % across, column / across, overlay, sClimb);
                put.add(overlay, sClimb);
                if (i == 0) {
                    merged.appendColumn(overlay, sClimb);
                } else {
                    merged.add(overlay, sClimb);
                }
            }
        }
        const SolidField one = added.build();
        for (SolidOverlay* overlay : { &put, &merged }) {
            const SolidField other = std::move(*overlay).finish();
            EXPECT_EQ(one.mColumns, other.mColumns);
            EXPECT_EQ(one.mLower, other.mLower);
            EXPECT_EQ(one.mUpper, other.mUpper);
            EXPECT_EQ(one.mAreas, other.mAreas);
        }
    }
}
} // namespace
} // namespace Nav::Tests
