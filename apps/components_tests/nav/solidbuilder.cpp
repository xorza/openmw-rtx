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
    EXPECT_EQ(SolidBuilder(builder).finish().getCount(), 0u);
    const auto add = [&](const std::int32_t lower, const std::int32_t upper, const std::uint8_t area) {
        builder.add(1, 0, { .mLower = lower, .mUpper = upper, .mArea = area }, sClimb);
        return getSpans(SolidBuilder(builder).finish(), 1);
    };
    EXPECT_EQ(add(10, 12, sGround), (Spans{ { 10, 12, sGround } }));
    EXPECT_EQ(add(20, 22, sWater), (Spans{ { 10, 12, sGround }, { 20, 22, sWater } }));
    EXPECT_EQ(add(13, 15, sWater), (Spans{ { 10, 12, sGround }, { 13, 15, sWater }, { 20, 22, sWater } }));
    // 17 is 5 over the first's top, and 2 over the second's.
    EXPECT_EQ(add(12, 17, sShut), (Spans{ { 10, 17, sGround }, { 20, 22, sWater } }));
    // 23 is 6 over it.
    EXPECT_EQ(add(17, 23, sShut), (Spans{ { 10, 23, sWater } }));
    EXPECT_EQ(add(0, 1, sGround), (Spans{ { 0, 1, sGround }, { 10, 23, sWater } }));
    EXPECT_EQ(getSpans(SolidBuilder(builder).finish(), 0), Spans());
    EXPECT_EQ(builder.getFloors(), (std::vector<std::int32_t>{ -1, 0 }));

    // The bridge reaches five above the ground. Raising its top to 16 first would lose that ground.
    builder.add(0, 0, { .mLower = 1, .mUpper = 4, .mArea = sGround }, sClimb);
    builder.add(0, 0, { .mLower = 9, .mUpper = 16, .mArea = sWater }, sClimb);
    builder.add(0, 0, { .mLower = 4, .mUpper = 9, .mArea = sShut }, sClimb);
    EXPECT_EQ(getSpans(std::move(builder).finish(), 0), (Spans{ { 1, 16, sGround } }));
}

/// A face at the last voxel that is counted is filled as one under it is.
TEST(NavSolidBuilderTest, aFaceAtTheTopOfTheFieldIsFilled) {
    constexpr std::int32_t most = SolidField::sHeightMost;
    const auto top = static_cast<float>(most);
    const std::array<std::int32_t, 3> indices{ 0, 1, 2 };
    const std::array areas{ sGround };
    for (const float height : { top - 0.5f, top }) {
        SCOPED_TRACE(height);
        SolidBuilder builder = makeBuilder(4, 4, most);
        for (const float at : { 50.5f, height }) {
            const std::array corners{ glm::vec3(0, at, 0), glm::vec3(0, at, 8), glm::vec3(8, at, 0) };
            rasterize({ .mCorners = corners, .mIndices = indices, .mAreas = areas }, sClimb, builder);
        }
        EXPECT_EQ(
            getSpans(std::move(builder).finish(), 5), (Spans{ { 50, 51, sGround }, { most - 1, most, sGround } })
        );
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
        const SolidField field = std::move(builder).finish();
        const SolidField sloped = std::move(second).finish();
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
    const SolidField from = std::move(first).finish();
    EXPECT_EQ(getSpans(from, 0).size(), 0u);
    EXPECT_EQ(getSpans(from, 9).size(), 4u);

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
        const SolidField one = std::move(added).finish();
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
