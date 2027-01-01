#include "delaunay.hpp"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <limits>

namespace Nav {
namespace {
std::size_t getNext(const std::size_t corner) {
    return corner == 2 ? 0 : corner + 1;
}

/// Whether `at` lies in the circle around a triangle, and by more than the arithmetic can be off.
bool isInCircle(const FinePlace& a, const FinePlace& b, const FinePlace& c, const FinePlace& at) {
    struct Offset {
        double mAcross;
        double mDown;
        double mSquared;
    };

    const auto from = [&](const FinePlace& corner) {
        const auto across = static_cast<double>(corner.mAcross - at.mAcross);
        const auto down = static_cast<double>(corner.mDown - at.mDown);
        return Offset{ .mAcross = across, .mDown = down, .mSquared = across * across + down * down };
    };
    const Offset toA = from(a);
    const Offset toB = from(b);
    const Offset toC = from(c);
    const double partA = toA.mSquared * (toB.mAcross * toC.mDown - toB.mDown * toC.mAcross);
    const double partB = toB.mSquared * (toC.mAcross * toA.mDown - toC.mDown * toA.mAcross);
    const double partC = toC.mSquared * (toA.mAcross * toB.mDown - toA.mDown * toB.mAcross);
    const auto most = [](const Offset& of, const Offset& one, const Offset& two) {
        return of.mSquared * (std::abs(one.mAcross * two.mDown) + std::abs(one.mDown * two.mAcross));
    };
    // After Jonathan Shewchuk's "Adaptive Precision Floating-Point Arithmetic and Fast Robust Geometric Predicates",
    // whose bound for this sum is a little over ten halves of the epsilon.
    const double slack = 8 * std::numeric_limits<double>::epsilon()
        * (most(toA, toB, toC) + most(toB, toC, toA) + most(toC, toA, toB));
    return partA + partB + partC < -slack;
}
} // namespace

std::int64_t FinePlace::getArea(const FinePlace& a, const FinePlace& b, const FinePlace& c) {
    const std::int64_t toB = b.mAcross - a.mAcross;
    const std::int64_t toC = c.mAcross - a.mAcross;
    return toC * (b.mDown - a.mDown) - toB * (c.mDown - a.mDown);
}

std::int64_t Delaunay::getArea(const std::int32_t a, const std::int32_t b, const std::int32_t c) const {
    return FinePlace::getArea(
        mPlaces[static_cast<std::size_t>(a)], mPlaces[static_cast<std::size_t>(b)], mPlaces[static_cast<std::size_t>(c)]
    );
}

void Delaunay::start(const std::span<const FinePlace> places, const std::span<const std::int32_t> outline) {
    assert(outline.size() >= 3);
    mPlaces.assign(places.begin(), places.end());
    mTriangles.clear();
    mPast.clear();
    mPending.clear();
    const auto count = static_cast<std::int32_t>(outline.size()) - 2;
    for (std::int32_t i = 0; i < count; ++i) {
        const auto corner = static_cast<std::size_t>(i);
        mTriangles.push_back({ outline[0], outline[corner + 1], outline[corner + 2] });
        mPast.push_back({ i - 1, sNone, i + 1 < count ? i + 1 : sNone });
        mPending.push_back({ .mTriangle = i, .mFrom = 0 });
    }
    turnPending();
}

void Delaunay::add(const FinePlace& place) {
    const std::size_t found = findTriangle(place);
    const auto vertex = static_cast<std::int32_t>(mPlaces.size());
    mPlaces.push_back(place);

    // One of the three is as thin as a line where the vertex lies on an edge, until that edge is turned.
    const Triangle corners = mTriangles[found];
    const std::array<std::int32_t, 3> past = mPast[found];
    const auto added = static_cast<std::int32_t>(mTriangles.size());
    const std::array<std::int32_t, 3> parts{ static_cast<std::int32_t>(found), added, added + 1 };
    mTriangles.resize(mTriangles.size() + 2);
    mPast.resize(mPast.size() + 2);
    for (std::size_t side = 0; side < 3; ++side) {
        const std::size_t next = getNext(side);
        const auto part = static_cast<std::size_t>(parts[side]);
        mTriangles[part] = { corners[side], corners[next], vertex };
        mPast[part] = { past[side], parts[next], parts[getNext(next)] };
        setPast(past[side], corners[next], parts[side]);
        mPending.push_back({ .mTriangle = parts[side], .mFrom = 0 });
    }
    turnPending();
}

std::size_t Delaunay::findTriangle(const FinePlace& place) const {
    const auto found = std::ranges::find_if(mTriangles, [&](const Triangle& triangle) {
        const auto isBeside = [&](const std::size_t side) {
            return FinePlace::getArea(
                       mPlaces[static_cast<std::size_t>(triangle[side])],
                       mPlaces[static_cast<std::size_t>(triangle[getNext(side)])], place
                   )
                >= 0;
        };
        return isBeside(0) && isBeside(1) && isBeside(2);
    });
    assert(found != mTriangles.end() && "a vertex outside the polygon");
    return static_cast<std::size_t>(found - mTriangles.begin());
}

void Delaunay::setPast(const std::int32_t triangle, const std::int32_t from, const std::int32_t past) {
    if (triangle == sNone) {
        return;
    }
    const Triangle& corners = mTriangles[static_cast<std::size_t>(triangle)];
    const auto side = std::ranges::find(corners, from) - corners.begin();
    assert(side < 3);
    mPast[static_cast<std::size_t>(triangle)][static_cast<std::size_t>(side)] = past;
}

/// Ends, as a turn either leaves fewer triangles with no area or lowers the surface that the vertices make when each
/// is raised by its distance squared, and there are only so many ways to cut a polygon.
void Delaunay::turnPending() {
    while (!mPending.empty()) {
        const auto [one, side] = mPending.back();
        mPending.pop_back();
        Triangle& corners = mTriangles[static_cast<std::size_t>(one)];
        std::array<std::int32_t, 3>& past = mPast[static_cast<std::size_t>(one)];
        const std::int32_t two = past[side];
        if (two == sNone) {
            continue;
        }
        const std::size_t sideTo = getNext(side);
        const std::size_t sideTop = getNext(sideTo);
        const std::int32_t from = corners[side];
        const std::int32_t to = corners[sideTo];
        const std::int32_t top = corners[sideTop];

        Triangle& others = mTriangles[static_cast<std::size_t>(two)];
        std::array<std::int32_t, 3>& otherPast = mPast[static_cast<std::size_t>(two)];
        const auto its = static_cast<std::size_t>(std::ranges::find(others, to) - others.begin());
        assert(its < 3);
        const std::size_t itsFrom = getNext(its);
        const std::size_t itsBottom = getNext(itsFrom);
        const std::int32_t bottom = others[itsBottom];
        if (getArea(from, bottom, top) <= 0 || getArea(bottom, to, top) <= 0) {
            continue;
        }
        const auto at = [&](const std::int32_t vertex) { return mPlaces[static_cast<std::size_t>(vertex)]; };
        if (getArea(from, to, top) > 0 && getArea(to, from, bottom) > 0
            && !isInCircle(at(from), at(to), at(top), at(bottom))) {
            continue;
        }

        const std::int32_t pastTo = past[sideTo];
        const std::int32_t pastTop = past[sideTop];
        const std::int32_t pastFrom = otherPast[itsFrom];
        const std::int32_t pastBottom = otherPast[itsBottom];
        corners = { from, bottom, top };
        past = { pastFrom, two, pastTop };
        others = { bottom, to, top };
        otherPast = { pastBottom, pastTo, one };
        setPast(pastFrom, bottom, one);
        setPast(pastTo, top, two);
        mPending.push_back({ .mTriangle = one, .mFrom = 0 });
        mPending.push_back({ .mTriangle = one, .mFrom = 2 });
        mPending.push_back({ .mTriangle = two, .mFrom = 0 });
        mPending.push_back({ .mTriangle = two, .mFrom = 1 });
    }
}
} // namespace Nav
