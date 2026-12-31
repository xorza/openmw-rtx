#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <tuple>
#include <vector>

#include <gtest/gtest.h>

#include <osg/Vec3f>

#include <components/nav/polygons/heightfield.hpp>
#include <components/nav/polygons/rasterize.hpp>

namespace Nav::Tests {
namespace {
constexpr std::int32_t sClimb = 5;
constexpr std::uint8_t sShut = 0;
constexpr std::uint8_t sWater = 1;
constexpr std::uint8_t sGround = 4;

/// Voxels of one unit, 9000 of them up.
Heightfield makeField(const std::int32_t across, const std::int32_t rows) {
    return Heightfield(
        { .mAcross = across,
            .mRows = rows,
            .mLeast = osg::Vec3f(),
            .mMost = osg::Vec3f(static_cast<float>(across), 9000.0f, static_cast<float>(rows)),
            .mCellSide = 1.0f,
            .mCellHeight = 1.0f }
    );
}

/// The lower end, the upper one and the area of each span of a column.
using Spans = std::vector<std::tuple<std::int32_t, std::int32_t, std::int32_t>>;

Spans getSpans(const Heightfield& field, const std::size_t column) {
    Spans spans;
    for (std::uint32_t place = field.getFirst(column); place != Heightfield::sNone;
        place = field.getSpan(place).mNext) {
        const Heightfield::Span& span = field.getSpan(place);
        spans.emplace_back(span.mLower, span.mUpper, span.mArea);
    }
    return spans;
}

/// Spans that touch are one, which walks as the greatest area whose top is within the climb of its own.
TEST(NavHeightfieldTest, spansThatTouchAreOne) {
    Heightfield field = makeField(2, 1);
    EXPECT_TRUE(field.isEmpty());
    const auto add = [&](const std::int32_t lower, const std::int32_t upper, const std::uint8_t area) {
        field.addSpan(1, 0, { .mLower = lower, .mUpper = upper, .mArea = area }, sClimb);
        return getSpans(field, 1);
    };
    EXPECT_EQ(add(10, 12, sGround), (Spans{ { 10, 12, sGround } }));
    EXPECT_EQ(add(20, 22, sWater), (Spans{ { 10, 12, sGround }, { 20, 22, sWater } }));
    EXPECT_EQ(add(13, 15, sWater), (Spans{ { 10, 12, sGround }, { 13, 15, sWater }, { 20, 22, sWater } }));
    // 17 is 5 over the first's top, and 2 over the second's.
    EXPECT_EQ(add(12, 17, sShut), (Spans{ { 10, 17, sGround }, { 20, 22, sWater } }));
    // 23 is 6 over it.
    EXPECT_EQ(add(17, 23, sShut), (Spans{ { 10, 23, sWater } }));
    EXPECT_EQ(add(0, 1, sGround), (Spans{ { 0, 1, sGround }, { 10, 23, sWater } }));
    EXPECT_EQ(getSpans(field, 0), Spans());
}

/// A span's ends are counted in 13 bits: a face at the last voxel, whose upper end would be one past them, is left out
/// as all above it is, and the column stays in order.
TEST(NavHeightfieldTest, aFaceAtTheTopOfTheFieldLeavesItsColumnInOrder) {
    for (const float top : { 8190.0f, 8191.0f, 8192.0f, 8999.0f }) {
        SCOPED_TRACE(top);
        Heightfield field = makeField(4, 4);
        for (const float height : { 50.5f, top }) {
            const std::array corners{ osg::Vec3f(0, height, 0), osg::Vec3f(0, height, 8), osg::Vec3f(8, height, 0) };
            const std::array<std::int32_t, 3> indices{ 0, 1, 2 };
            const std::array areas{ sGround };
            rasterize({ .mCorners = corners, .mIndices = indices, .mAreas = areas }, sClimb, field);
        }
        Spans spans{ { 50, 51, sGround } };
        if (top < 8191) {
            spans.emplace_back(8190, 8191, sGround);
        }
        EXPECT_EQ(getSpans(field, 5), spans);
    }
}

/// **A field copied is the field added span by span**, and takes more spans after: columns of none, one and many, and
/// one that the top cuts.
TEST(NavHeightfieldTest, aCopyIsTheFieldAddedSpanBySpan) {
    constexpr std::int32_t across = 100;
    constexpr std::int32_t rows = 60;
    Heightfield from = makeField(across, rows);
    for (std::int32_t column = 0; column < across * rows; ++column) {
        for (std::int32_t i = 0; i < column % 5; ++i) {
            const std::int32_t lower = i * 2700 + column % 7;
            from.addSpan(
                column % across, column / across,
                { .mLower = lower, .mUpper = lower + 60, .mArea = i % 2 == 0 ? sGround : sShut }, sClimb
            );
        }
    }
    EXPECT_EQ(getSpans(from, 0).size(), 0u);
    EXPECT_EQ(getSpans(from, 9).size(), 4u);

    // As far as cuts the fourth span of a column, whose lower ends are at 8100 to 8106, and then leaves it out.
    for (const std::int32_t raised : { 0, 50, 90, 8191 }) {
        SCOPED_TRACE(raised);
        Heightfield added = makeField(across, rows);
        Heightfield copied = makeField(across, rows);
        copied.addSpans(from, raised);
        for (std::int32_t column = 0; column < across * rows; ++column) {
            for (const auto& [lower, upper, area] : getSpans(from, static_cast<std::size_t>(column))) {
                const SolidSpan span{ .mLower = lower + raised,
                    .mUpper = std::min(upper + raised, Heightfield::sHeightMost),
                    .mArea = static_cast<std::uint8_t>(area) };
                if (span.mLower < span.mUpper) {
                    added.addSpan(column % across, column / across, span, sClimb);
                }
            }
        }
        // Water between two, and against one.
        for (Heightfield* const field : { &added, &copied }) {
            for (std::int32_t column = 0; column < across * rows; ++column) {
                field->addSpan(
                    column % across, column / across, { .mLower = 2700, .mUpper = 2701, .mArea = sWater }, sClimb
                );
            }
        }
        for (std::size_t column = 0; column < copied.getColumnCount(); ++column) {
            ASSERT_EQ(getSpans(copied, column), getSpans(added, column)) << column;
        }
    }
}
} // namespace
} // namespace Nav::Tests
