#include <cstdint>
#include <sstream>
#include <type_traits>

#include <gtest/gtest.h>

#include <glm/vec3.hpp>

#include <components/measures/worldposition.hpp>

namespace Measures {
namespace {
/// **Nothing narrows a position unasked, and nothing makes one of a vector unasked**: `glm::dvec3` goes to
/// a `glm::vec3` wherever one is taken, and a position goes to neither. Two positions are not added,
/// nor one scaled.
template <class A, class B>
concept Added = requires(A a, B b) { a + b; };

template <class A, class B>
concept Scaled = requires(A a, B b) { a * b; };

static_assert(std::is_convertible_v<glm::dvec3, glm::vec3>, "what the type is there to refuse");
static_assert(!std::is_convertible_v<WorldPosition, glm::vec3>);
static_assert(!std::is_constructible_v<glm::vec3, WorldPosition>);
static_assert(!std::is_convertible_v<WorldPosition, glm::dvec3>);
static_assert(!std::is_convertible_v<glm::dvec3, WorldPosition>);
static_assert(!std::is_convertible_v<glm::vec3, WorldPosition>);
static_assert(std::is_constructible_v<WorldPosition, glm::dvec3>);
static_assert(std::is_constructible_v<WorldPosition, glm::vec3>, "a record's floats widen where it is said");
static_assert(Added<WorldPosition, glm::dvec3>);
static_assert(Added<WorldPosition, glm::vec3>, "an offset in floats widens");
static_assert(!Added<WorldPosition, WorldPosition>);
static_assert(!Added<glm::dvec3, WorldPosition>);
static_assert(!Scaled<WorldPosition, double>);
static_assert(sizeof(WorldPosition) == 3 * sizeof(double));

/// **A position leaves whole by `fromOrigin` and to the nearest floats by `narrowed`.** -966,934.37109375
/// is a 256th short of a float, which steps by a sixteenth there; 94,475.689453125 a 512th past one, which
/// steps by a 128th.
TEST(WorldPositionTest, aPositionLeavesWholeOrNarrowedByName) {
    constexpr WorldPosition far(-966934.37109375, 94475.689453125, 8477.25);
    EXPECT_EQ(far.x(), -966934.37109375);
    EXPECT_EQ(far.y(), 94475.689453125);
    EXPECT_EQ(far.z(), 8477.25);
    EXPECT_EQ(far.fromOrigin(), glm::dvec3(-966934.37109375, 94475.689453125, 8477.25));
    EXPECT_EQ(far.narrowed(), glm::vec3(-966934.375f, 94475.6875f, 8477.25f));

    EXPECT_EQ(WorldPosition(glm::dvec3(-966934.37109375, 94475.689453125, 8477.25)), far);
    EXPECT_EQ(WorldPosition(glm::vec3(1.5f, -2.25f, 3.0f)), WorldPosition(1.5, -2.25, 3.0));
    EXPECT_EQ(WorldPosition(), WorldPosition(0.0, 0.0, 0.0));
    EXPECT_NE(far, WorldPosition(-966934.375, 94475.689453125, 8477.25));
    EXPECT_NE(far, WorldPosition(-966934.37109375, 94475.6875, 8477.25));
    EXPECT_NE(far, WorldPosition(-966934.37109375, 94475.689453125, 8477.0));
}

/// **Two positions differ by an offset, and a position moved by one is a position**, each axis its own
/// and to the bit: quarters and sixteenths, which a double holds a million units out.
TEST(WorldPositionTest, positionsDifferByAnOffsetAndMoveByOne) {
    const WorldPosition from(-966934.375, 94475.5, 8477.25);
    const WorldPosition to(-966933.3125, 94470.25, 8480.0);
    const glm::dvec3 between = to - from;
    EXPECT_EQ(between, glm::dvec3(1.0625, -5.25, 2.75));
    EXPECT_EQ(from - to, glm::dvec3(-1.0625, 5.25, -2.75));

    EXPECT_EQ(from + between, to);
    EXPECT_EQ(to - between, from);
    EXPECT_EQ(from + glm::vec3(1.0625f, -5.25f, 2.75f), to);

    WorldPosition moved = from;
    moved += between;
    EXPECT_EQ(moved, to);
    moved -= between;
    EXPECT_EQ(moved, from);
}

/// **Sixty-four steps of a 64th of a unit are one unit a million units out**, where each is a quarter of a
/// float's step and lost on one.
TEST(WorldPositionTest, stepsSmallerThanAFloatsStepAddUp) {
    WorldPosition walked(-966934.375, 0.0, 0.0);
    ASSERT_EQ(walked.narrowed().x + 1.0f / 64.0f, walked.narrowed().x);
    for (std::int32_t step = 0; step < 64; ++step) {
        walked += glm::dvec3(1.0 / 64.0, 0.0, 0.0);
    }
    EXPECT_EQ(walked, WorldPosition(-966933.375, 0.0, 0.0));
}

/// **A position prints every digit that tells it from its neighbours**, and leaves the stream's precision
/// as it found it.
TEST(WorldPositionTest, aPositionPrintsWhole) {
    std::ostringstream text;
    text << WorldPosition(-966934.37109375, 94475.6875, 0.5) << ' ' << 1.0 / 3.0;
    EXPECT_EQ(text.str(), "(-966934.37109375, 94475.6875, 0.5) 0.333333");
}
} // namespace
} // namespace Measures
