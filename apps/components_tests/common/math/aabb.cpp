#include <cstdint>
#include <limits>

#include <gtest/gtest.h>

#include <glm/vec3.hpp>

#include <components/common/math/aabb.hpp>

namespace Common {
namespace {
constexpr float sNaN = std::numeric_limits<float>::quiet_NaN();

/// **An empty box holds nothing and adds nothing**: joined to another it leaves it as it was, no point stands in it,
/// and it meets no box, not one as wide as the numbers go.
TEST(CommonAabbTest, anEmptyBoxHoldsNothing) {
    const Aabb<float> empty;
    EXPECT_TRUE(empty.isEmpty());
    EXPECT_FALSE(empty.contains(glm::vec3()));

    const Aabb<float> unit{ .mMin = glm::vec3(0.0f), .mMax = glm::vec3(1.0f) };
    const Aabb<float> whole{ .mMin = glm::vec3(std::numeric_limits<float>::lowest()),
        .mMax = glm::vec3(std::numeric_limits<float>::max()) };
    EXPECT_FALSE(empty.intersects(whole));
    EXPECT_FALSE(whole.intersects(empty));
    EXPECT_TRUE(empty.intersection(unit).isEmpty());

    Aabb<float> joined = unit;
    joined.expandBy(empty);
    EXPECT_EQ(joined, unit);

    Aabb<float> taken;
    taken.expandBy(unit);
    EXPECT_EQ(taken, unit);
}

/// A box grows to its furthest points on each axis by itself, the first of them setting both sides, and one point is a
/// box of no size that is not empty.
TEST(CommonAabbTest, aBoxGrowsToItsFurthestPoints) {
    Aabb<float> box;
    box.expandBy(glm::vec3(1.0f, -2.0f, 3.0f));
    EXPECT_FALSE(box.isEmpty());
    EXPECT_EQ(box.size(), glm::vec3(0.0f));

    box.expandBy(glm::vec3(-1.0f, 4.0f, 3.5f));
    EXPECT_EQ(box.mMin, glm::vec3(-1.0f, -2.0f, 3.0f));
    EXPECT_EQ(box.mMax, glm::vec3(1.0f, 4.0f, 3.5f));
    EXPECT_EQ(box.center(), glm::vec3(0.0f, 1.0f, 3.25f));
    EXPECT_EQ(box.size(), glm::vec3(2.0f, 6.0f, 0.5f));
}

/// A coordinate that is no number leaves its own axis alone, and a box that has only such on one is empty.
TEST(CommonAabbTest, aCoordinateOfNoNumberMovesNothing) {
    Aabb<float> box{ .mMin = glm::vec3(0.0f), .mMax = glm::vec3(1.0f) };
    box.expandBy(glm::vec3(sNaN, 2.0f, 0.5f));
    EXPECT_EQ(box.mMin, glm::vec3(0.0f));
    EXPECT_EQ(box.mMax, glm::vec3(1.0f, 2.0f, 1.0f));

    Aabb<float> none;
    none.expandBy(glm::vec3(sNaN, 2.0f, 0.5f));
    EXPECT_TRUE(none.isEmpty());
}

/// The corner's bits pick x, y and z in that order, which is OSG's.
TEST(CommonAabbTest, aCornersBitsPickItsAxes) {
    const Aabb<float> box{ .mMin = glm::vec3(1.0f, 2.0f, 3.0f), .mMax = glm::vec3(10.0f, 20.0f, 30.0f) };
    for (std::uint32_t index = 0; index < 8; ++index) {
        const glm::vec3 expected(
            index % 2 == 1 ? 10.0f : 1.0f, index / 2 % 2 == 1 ? 20.0f : 2.0f, index / 4 == 1 ? 30.0f : 3.0f
        );
        EXPECT_EQ(box.corner(index), expected) << index;
    }
}

/// Faces count: a point on one stands inside, and two boxes that touch at one meet in a box of no depth. Apart on any
/// one axis they meet in none.
TEST(CommonAabbTest, facesCount) {
    const Aabb<float> box{ .mMin = glm::vec3(0.0f), .mMax = glm::vec3(1.0f) };
    EXPECT_TRUE(box.contains(glm::vec3(1.0f, 0.0f, 0.5f)));
    for (glm::length_t axis = 0; axis < 3; ++axis) {
        glm::vec3 past(0.5f);
        past[axis] = 1.25f;
        EXPECT_FALSE(box.contains(past)) << axis;
        past[axis] = -0.25f;
        EXPECT_FALSE(box.contains(past)) << axis;

        Aabb<float> beside = box;
        beside.mMin[axis] = 1.0f;
        beside.mMax[axis] = 2.0f;
        EXPECT_TRUE(box.intersects(beside)) << axis;
        Aabb<float> face = box;
        face.mMin[axis] = 1.0f;
        EXPECT_EQ(box.intersection(beside), face) << axis;

        beside.mMin[axis] = 1.5f;
        EXPECT_FALSE(box.intersects(beside)) << axis;
        EXPECT_FALSE(beside.intersects(box)) << axis;
        EXPECT_TRUE(box.intersection(beside).isEmpty()) << axis;
    }
}
} // namespace
} // namespace Common
