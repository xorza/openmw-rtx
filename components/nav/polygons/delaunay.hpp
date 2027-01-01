#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace Nav {
/// A triangle's corners by their numbers.
using Triangle = std::array<std::int32_t, 3>;

/// A place seen from above, in parts of a column: whole numbers, so that which side of a line it lies on is exact.
struct FinePlace {
    static constexpr std::int32_t sPerColumn = 4096;

    std::int32_t mAcross = 0;
    std::int32_t mDown = 0;

    /// Twice the area of a triangle, above nought where its corners go the way around that a polygon's do.
    static std::int64_t getArea(const FinePlace& a, const FinePlace& b, const FinePlace& c);
};

/// Cuts a polygon into triangles of which none has a vertex in its circle, and takes more vertices inside it one at a
/// time. They cover it once at every step: a vertex divides the triangle it lies in, and an edge is only ever turned
/// inside the two triangles beside it.
class Delaunay {
public:
    /// `outline` goes around a convex polygon by the numbers of its vertices in `places`, of which some may lie along
    /// its edges.
    void start(std::span<const FinePlace> places, std::span<const std::int32_t> outline);

    /// Adds a vertex inside the polygon and off its edge, and turns edges until no triangle has a vertex in its circle.
    void add(const FinePlace& place);

    std::span<const Triangle> getTriangles() const { return mTriangles; }

private:
    static constexpr std::int32_t sNone = -1;

    /// The side of a triangle from one of its corners to the next.
    struct Side {
        std::int32_t mTriangle;
        std::size_t mFrom;
    };

    std::vector<FinePlace> mPlaces;
    std::vector<Triangle> mTriangles;

    /// The triangle past each side of each, or none.
    std::vector<std::array<std::int32_t, 3>> mPast;

    /// The sides to look at still.
    std::vector<Side> mPending;

    std::int64_t getArea(std::int32_t a, std::int32_t b, std::int32_t c) const;

    std::size_t findTriangle(const FinePlace& place) const;

    /// Sets what lies past the side of `triangle` that begins at the vertex `from`.
    void setPast(std::int32_t triangle, std::int32_t from, std::int32_t past);

    void turnPending();
};
} // namespace Nav
