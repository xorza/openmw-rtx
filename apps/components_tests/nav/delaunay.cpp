#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <numeric>
#include <random>
#include <span>
#include <vector>

#include <gtest/gtest.h>

#include <components/nav/polygons/delaunay.hpp>

namespace Nav::Tests {
namespace {
/// Above nought where `at` lies in the circle around a triangle. Exact for places less than 2^14 apart.
std::int64_t getDepthInCircle(const FinePlace& a, const FinePlace& b, const FinePlace& c, const FinePlace& at) {
    const auto lift = [&](const FinePlace& corner) {
        const std::int64_t across = corner.mAcross - at.mAcross;
        const std::int64_t down = corner.mDown - at.mDown;
        return across * across + down * down;
    };
    return lift(a) * FinePlace::getArea(at, b, c) + lift(b) * FinePlace::getArea(at, c, a)
        + lift(c) * FinePlace::getArea(at, a, b);
}

/// That the triangles cover a polygon of twice the area `area` once, and that none has a vertex in its circle.
void expectCut(const Delaunay& cut, const std::span<const FinePlace> places, const std::int64_t area) {
    std::int64_t sum = 0;
    for (const Triangle& triangle : cut.getTriangles()) {
        const auto at = [&](const std::size_t corner) { return places[static_cast<std::size_t>(triangle[corner])]; };
        const std::int64_t own = FinePlace::getArea(at(0), at(1), at(2));
        EXPECT_GT(own, 0);
        sum += own;
        for (const FinePlace& place : places) {
            EXPECT_LE(getDepthInCircle(at(0), at(1), at(2), place), 0);
        }
    }
    EXPECT_EQ(sum, area);
}

/// A square of `side`, each edge in four parts, the way around that has an area above nought.
std::vector<FinePlace> makeSquare(const std::int32_t side) {
    std::vector<FinePlace> places;
    places.reserve(16);
    const std::int32_t part = side / 4;
    for (std::int32_t i = 0; i < 4; ++i) {
        places.push_back({ .mAcross = 0, .mDown = i * part });
    }
    for (std::int32_t i = 0; i < 4; ++i) {
        places.push_back({ .mAcross = i * part, .mDown = side });
    }
    for (std::int32_t i = 0; i < 4; ++i) {
        places.push_back({ .mAcross = side, .mDown = side - i * part });
    }
    for (std::int32_t i = 0; i < 4; ++i) {
        places.push_back({ .mAcross = side - i * part, .mDown = 0 });
    }
    return places;
}

std::vector<std::int32_t> number(const std::vector<FinePlace>& places) {
    std::vector<std::int32_t> outline(places.size());
    std::iota(outline.begin(), outline.end(), 0);
    return outline;
}

/// The first three vertices of each start lie on one line, and so make no triangle with any area.
TEST(NavDelaunayTest, verticesAlongAnEdgeAreEachACornerOfSomeTriangle) {
    constexpr std::int32_t side = 64;
    std::vector<FinePlace> places = makeSquare(side);
    Delaunay cut;
    for (std::int32_t first = 0; first < 16; ++first) {
        SCOPED_TRACE(first);
        std::vector<std::int32_t> outline = number(places);
        std::ranges::rotate(outline, outline.begin() + first);
        cut.start(places, outline);
        EXPECT_EQ(cut.getTriangles().size(), 14u);
        expectCut(cut, places, 2 * side * side);
    }
}

/// On a grid, where most vertices lie on an edge between two others and on the circle of four.
TEST(NavDelaunayTest, aVertexOnAnEdgeOrACircleDividesTheGroundOnce) {
    constexpr std::int32_t side = 64;
    std::vector<FinePlace> places = makeSquare(side);
    Delaunay cut;
    cut.start(places, number(places));
    std::size_t count = 14;
    for (std::int32_t down = 8; down < side; down += 8) {
        for (std::int32_t across = 8; across < side; across += 8) {
            places.push_back({ .mAcross = across, .mDown = down });
            cut.add(places.back());
            count += 2;
            ASSERT_EQ(cut.getTriangles().size(), count);
            expectCut(cut, places, 2 * side * side);
        }
    }
}

/// Three vertices one part of a column off a line leave triangles as thin as they get.
TEST(NavDelaunayTest, verticesNextToALineOverlapNothing) {
    constexpr std::int32_t side = 1600;
    Delaunay cut;
    for (std::uint32_t seed = 0; seed < 50; ++seed) {
        SCOPED_TRACE(seed);
        std::mt19937 random(seed);
        std::vector<FinePlace> places = makeSquare(side);
        cut.start(places, number(places));
        for (std::int32_t i = 1; i < 32; ++i) {
            const std::int32_t along = i * 50;
            const std::int32_t off = static_cast<std::int32_t>(random() % 3) - 1;
            places.push_back({ .mAcross = along, .mDown = along + off });
            cut.add(places.back());
        }
        expectCut(cut, places, 2 * side * side);
    }
}

/// What the triangles are does not hang on the order, but where four vertices lie on one circle.
TEST(NavDelaunayTest, anyOrderGivesTheSameTriangles) {
    constexpr std::array<FinePlace, 4> corners{ { { .mAcross = 0, .mDown = 0 }, { .mAcross = 7, .mDown = 1000 },
        { .mAcross = 1100, .mDown = 900 }, { .mAcross = 1000, .mDown = -20 } } };
    constexpr std::array<FinePlace, 3> inside{ { { .mAcross = 200, .mDown = 310 }, { .mAcross = 810, .mDown = 420 },
        { .mAcross = 530, .mDown = 777 } } };
    const auto getCorners = [&](const std::array<std::size_t, 3>& order) {
        std::vector<FinePlace> places(corners.begin(), corners.end());
        Delaunay cut;
        cut.start(places, number(places));
        for (const std::size_t i : order) {
            places.push_back(inside[i]);
            cut.add(inside[i]);
        }
        std::vector<std::array<std::int32_t, 3>> triangles;
        for (const Triangle& triangle : cut.getTriangles()) {
            auto& across = triangles.emplace_back();
            for (std::size_t i = 0; i < 3; ++i) {
                across[i] = places[static_cast<std::size_t>(triangle[i])].mAcross;
            }
            std::ranges::sort(across);
        }
        std::ranges::sort(triangles);
        return triangles;
    };
    const auto triangles = getCorners({ 0, 1, 2 });
    EXPECT_EQ(triangles.size(), 8u);
    EXPECT_EQ(getCorners({ 2, 1, 0 }), triangles);
    EXPECT_EQ(getCorners({ 1, 0, 2 }), triangles);
}
} // namespace
} // namespace Nav::Tests
