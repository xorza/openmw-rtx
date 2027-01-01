// Copyright (c) 2009-2010 Mikko Mononen memon@inside.org
//
// This software is provided 'as-is', without any express or implied
// warranty.  In no event will the authors be held liable for any damages
// arising from the use of this software.
// Permission is granted to anyone to use this software for any purpose,
// including commercial applications, and to alter it and redistribute it
// freely, subject to the following restrictions:
// 1. The origin of this software must not be misrepresented; you must not
//    claim that you wrote the original software. If you use this software
//    in a product, an acknowledgment in the product documentation would be
//    appreciated but is not required.
// 2. Altered source versions must be plainly marked as such, and must not be
//    misrepresented as being the original software.
// 3. This notice may not be removed or altered from any source distribution.
//
// This is an altered version of Recast (github.com/recastnavigation/recastnavigation), and not the original.

#include "heightdetail.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cassert>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <limits>
#include <optional>
#include <span>
#include <utility>
#include <vector>

#include <glm/geometric.hpp>
#include <glm/vec3.hpp>
#include <smmintrin.h>

#include <components/debug/debuglog.hpp>
#include <components/nav/types/voxelcorner.hpp>

#include "directions.hpp"
#include "fulllayers.hpp"
#include "openfield.hpp"
#include "polygonmesh.hpp"

namespace Nav {
namespace {
/// The most vertices and triangles of one polygon's detail.
constexpr std::size_t sVerticesMost = 127;
constexpr std::size_t sTrianglesMost = 255;

/// The most places an edge is measured at.
constexpr std::size_t sEdgeSamplesMost = 32;

constexpr float sFar = std::numeric_limits<float>::max();

using Triangle = std::array<std::int32_t, 3>;

/// Seen from above, as all that follows but where it says so.
float dot(const glm::vec3& a, const glm::vec3& b) {
    return a.x * b.x + a.z * b.z;
}

float getDistance(const glm::vec3& a, const glm::vec3& b) {
    const float x = b.x - a.x;
    const float z = b.z - a.z;
    return std::sqrt(x * x + z * z);
}

/// Twice the area of a triangle.
float getArea(const glm::vec3& a, const glm::vec3& b, const glm::vec3& c) {
    const float bx = b.x - a.x;
    const float bz = b.z - a.z;
    const float cx = c.x - a.x;
    const float cz = c.z - a.z;
    return bx * cz - bz * cx;
}

/// How far along `ab` the place nearest to it lies, from nought to one.
float getAlong(const float projected, const float lengthSquared) {
    const float t = lengthSquared > 0 ? projected / lengthSquared : projected;
    return std::clamp(t, 0.0f, 1.0f);
}

float getDistanceToLineSquared(const glm::vec3& at, const glm::vec3& a, const glm::vec3& b) {
    const float x = b.x - a.x;
    const float z = b.z - a.z;
    const float t = getAlong(x * (at.x - a.x) + z * (at.z - a.z), x * x + z * z);
    const float offX = a.x + t * x - at.x;
    const float offZ = a.z + t * z - at.z;
    return offX * offX + offZ * offZ;
}

/// With its height.
float getDistanceToSlopeSquared(const glm::vec3& at, const glm::vec3& a, const glm::vec3& b) {
    const glm::vec3 line = b - a;
    const float t = getAlong(glm::dot(line, at - a), glm::dot(line, line));
    const glm::vec3 off(a.x + t * line.x - at.x, a.y + t * line.y - at.y, a.z + t * line.z - at.z);
    return glm::dot(off, off);
}

struct Circle {
    glm::vec3 mCentre;
    float mRadius = 0.0f;
};

/// Around the three corners, or of no size at `a` where they lie on a line.
Circle getCircleAround(const glm::vec3& a, const glm::vec3& b, const glm::vec3& c) {
    // From `a`, where floats are finest.
    const glm::vec3 toB = b - a;
    const glm::vec3 toC = c - a;
    const float area = getArea(glm::vec3(), toB, toC);
    if (!(std::abs(area) > 1e-6f)) {
        return { .mCentre = a };
    }
    const float squaredB = dot(toB, toB);
    const float squaredC = dot(toC, toC);
    const glm::vec3 centre(
        (squaredB * toC.z + squaredC * -toB.z) / (2 * area), 0.0f, (squaredB * -toC.x + squaredC * toB.x) / (2 * area)
    );
    return { .mCentre = centre + a, .mRadius = getDistance(centre, glm::vec3()) };
}

/// A triangle's coefficients, broadcast once for all groups of four samples.
struct Slope {
    struct Point {
        __m128 mX;
        __m128 mY;
        __m128 mZ;
    };

    Point mOrigin;
    Point mToC;
    Point mToB;
    __m128 mDotCc;
    __m128 mDotCb;
    __m128 mDotBb;
    __m128 mPerDeterminant;
    std::int32_t mKey;
};

/// A triangle's corners in their order, of which there are 127 at most.
std::int32_t pack(const Triangle& triangle) {
    return (triangle[0] << 14) | (triangle[1] << 7) | triangle[2];
}

Slope makeSlope(const std::vector<glm::vec3>& vertices, const Triangle& triangle) {
    const auto repeat = [](const glm::vec3& v) {
        return Slope::Point{ .mX = _mm_set1_ps(v.x), .mY = _mm_set1_ps(v.y), .mZ = _mm_set1_ps(v.z) };
    };
    const glm::vec3& origin = vertices[static_cast<std::size_t>(triangle[0])];
    const glm::vec3 b = vertices[static_cast<std::size_t>(triangle[1])] - origin;
    const glm::vec3 c = vertices[static_cast<std::size_t>(triangle[2])] - origin;
    const float cc = dot(c, c);
    const float cb = dot(c, b);
    const float bb = dot(b, b);
    return Slope{ .mOrigin = repeat(origin),
        .mToC = repeat(c),
        .mToB = repeat(b),
        .mDotCc = _mm_set1_ps(cc),
        .mDotCb = _mm_set1_ps(cb),
        .mDotBb = _mm_set1_ps(bb),
        .mPerDeterminant = _mm_set1_ps(1.0f / (cc * bb - cb * cb)),
        .mKey = pack(triangle) };
}

/// The triangles of a polygon's detail, which gets its vertices one at a time.
class Slopes {
public:
    Slopes()
        : mThirds(std::size_t{ 128 } * 128) {}

    /// Takes the triangles of another polygon.
    void start(const std::vector<glm::vec3>& vertices, const std::vector<Triangle>& triangles) {
        forget();
        mSlopes.clear();
        update(vertices, triangles);
    }

    /// Takes those the same polygon has with one vertex more.
    void update(const std::vector<glm::vec3>& vertices, const std::vector<Triangle>& triangles) {
        mNext.resize(triangles.size());
        mFreshCount = 0;
        std::size_t kept = triangles.size();
        for (const Triangle& triangle : triangles) {
            mNext[holds(pack(triangle)) ? --kept : mFreshCount++] = makeSlope(vertices, triangle);
        }
        forget();
        mSlopes.swap(mNext);
        for (const Slope& slope : mSlopes) {
            mThirds[static_cast<std::size_t>(slope.mKey >> 7)] = static_cast<std::uint8_t>((slope.mKey & 127) + 1);
        }
    }

    /// Whether a triangle with the same corners in the same order is here. It may be told as gone where two of them
    /// share their first two corners, and never as here where it is not.
    bool holds(const std::int32_t key) const { return mThirds[static_cast<std::size_t>(key >> 7)] == (key & 127) + 1; }

    /// Those the last update brought come first.
    std::span<const Slope> getAll() const { return mSlopes; }

    std::span<const Slope> getFresh() const { return getAll().first(mFreshCount); }

private:
    std::vector<Slope> mSlopes;
    std::vector<Slope> mNext;
    std::size_t mFreshCount = 0;

    /// By a triangle's first two corners, one more than its third, and nought for no triangle.
    std::vector<std::uint8_t> mThirds;

    void forget() {
        for (const Slope& slope : mSlopes) {
            mThirds[static_cast<std::size_t>(slope.mKey >> 7)] = 0;
        }
    }
};

/// Four samples against the same triangle. A taken sample has negative error, so no triangle can improve it.
struct Samples {
    static constexpr std::size_t sCount = 4;

    std::array<float, sCount> mX{};
    std::array<float, sCount> mY{};
    std::array<float, sCount> mZ{};
    std::array<float, sCount> mError{ -1, -1, -1, -1 };
    std::array<std::int32_t, sCount> mNearest{};

    void add(const std::size_t at, const glm::vec3& point) {
        mX[at] = point.x;
        mY[at] = point.y;
        mZ[at] = point.z;
        mError[at] = sFar;
    }

    void update(const Slopes& slopes) {
        auto candidates = slopes.getFresh();
        for (std::size_t i = 0; i < sCount; ++i) {
            if (mError[i] >= 0 && mError[i] != sFar && !slopes.holds(mNearest[i])) {
                mError[i] = sFar;
                candidates = slopes.getAll();
            }
        }

        // Keep samples just across a shared edge through rounding of the barycentric coordinates.
        constexpr float tolerance = 1e-4f;
        const __m128 lo = _mm_set1_ps(-tolerance);
        const __m128 hi = _mm_set1_ps(1 + tolerance);
        const __m128 x = _mm_loadu_ps(mX.data());
        const __m128 y = _mm_loadu_ps(mY.data());
        const __m128 z = _mm_loadu_ps(mZ.data());
        __m128 errors = _mm_loadu_ps(mError.data());
        auto keys = std::bit_cast<__m128>(mNearest);
        for (const Slope& slope : candidates) {
            const __m128 dx = _mm_sub_ps(x, slope.mOrigin.mX);
            const __m128 dz = _mm_sub_ps(z, slope.mOrigin.mZ);
            const auto project = [&](const Slope::Point& side) {
                return _mm_add_ps(_mm_mul_ps(side.mX, dx), _mm_mul_ps(side.mZ, dz));
            };
            const __m128 dotC = project(slope.mToC);
            const __m128 dotB = project(slope.mToB);
            const auto along = [&](const __m128 dot, const __m128 a, const __m128 b) {
                return _mm_mul_ps(_mm_sub_ps(_mm_mul_ps(dot, a), _mm_mul_ps(slope.mDotCb, b)), slope.mPerDeterminant);
            };
            const __m128 u = along(slope.mDotBb, dotC, dotB);
            const __m128 v = along(slope.mDotCc, dotB, dotC);
            const __m128 inside
                = _mm_and_ps(_mm_and_ps(_mm_cmpge_ps(u, lo), _mm_cmpge_ps(v, lo)), _mm_cmple_ps(_mm_add_ps(u, v), hi));
            const __m128 height
                = _mm_add_ps(_mm_add_ps(slope.mOrigin.mY, _mm_mul_ps(slope.mToC.mY, u)), _mm_mul_ps(slope.mToB.mY, v));
            const __m128 error = _mm_andnot_ps(_mm_set1_ps(-0.f), _mm_sub_ps(height, y));
            const __m128 closer = _mm_and_ps(inside, _mm_cmplt_ps(error, errors));
            errors = _mm_blendv_ps(errors, error, closer);
            keys = _mm_blendv_ps(keys, _mm_castsi128_ps(_mm_set1_epi32(slope.mKey)), closer);
        }
        _mm_storeu_ps(mError.data(), errors);
        mNearest = std::bit_cast<decltype(mNearest)>(keys);
    }
};

/// How far from the edge of `polygon` a place lies, below nought inside it.
float getDistanceToEdge(const std::span<const glm::vec3> polygon, const glm::vec3& at) {
    float least = sFar;
    bool isInside = false;
    for (std::size_t i = 0, j = polygon.size() - 1; i < polygon.size(); j = i++) {
        const glm::vec3& a = polygon[i];
        const glm::vec3& b = polygon[j];
        if ((a.z > at.z) != (b.z > at.z) && at.x < (b.x - a.x) * (at.z - a.z) / (b.z - a.z) + a.x) {
            isInside = !isInside;
        }
        least = std::min(least, getDistanceToLineSquared(at, b, a));
    }
    return isInside ? -least : least;
}

/// How thin a polygon is: the least that its corners lie from one of its edges at most.
float getThickness(const std::span<const glm::vec3> polygon) {
    float least = sFar;
    for (std::size_t i = 0; i < polygon.size(); ++i) {
        const std::size_t next = (i + 1) % polygon.size();
        float most = 0;
        for (std::size_t j = 0; j < polygon.size(); ++j) {
            if (j != i && j != next) {
                most = std::max(most, getDistanceToLineSquared(polygon[j], polygon[i], polygon[next]));
            }
        }
        least = std::min(least, most);
    }
    return std::sqrt(least);
}

/// The heights of a polygon's own ground, over the columns around it.
class HeightPatch {
public:
    static constexpr std::int32_t sNoHeight = std::numeric_limits<std::int32_t>::max();

    void start(std::int32_t column, std::int32_t row, std::int32_t across, std::int32_t rows) {
        mColumn = column;
        mRow = row;
        mAcross = across;
        mRows = rows;
    }

    void useLayer(const FullLayers& layers, const std::size_t layer) {
        assert(layer < layers.getLayerCount());
        mFull.emplace(layers, layer);
    }

    void clear(const std::int32_t height) {
        mFull.reset();
        // The flood fill visits only missing samples. A filled rim lets it test a neighbour in one read.
        const auto stride = static_cast<std::size_t>(getStride());
        mHeights.assign(stride * static_cast<std::size_t>(mRows + 2), height);
        if (height == sNoHeight) {
            std::fill_n(mHeights.data(), stride, 0);
            std::fill_n(mHeights.data() + mHeights.size() - stride, stride, 0);
            for (std::size_t i = stride; i < mHeights.size() - stride; i += stride) {
                mHeights[i] = 0;
                mHeights[i + stride - 1] = 0;
            }
        }
    }

    std::int32_t getColumn() const { return mColumn; }

    std::int32_t getRow() const { return mRow; }

    std::int32_t getAcross() const { return mAcross; }

    std::int32_t getRows() const { return mRows; }

    std::int32_t getStride() const { return mAcross + 2; }

    /// Whether a column of the field is one of the patch's.
    bool covers(const std::int32_t column, const std::int32_t row) const {
        return column >= mColumn && column < mColumn + mAcross && row >= mRow && row < mRow + mRows;
    }

    std::int32_t& at(const std::int32_t column, const std::int32_t row) { return mHeights[index(column, row)]; }

    std::int32_t get(const std::int32_t column, const std::int32_t row) const { return mHeights[index(column, row)]; }

    /// The height at a column, or, where there is none, the one nearest to `level` of the first ring around it that has
    /// any, up to `radius` columns away. `perVoxel` is a voxel in the units of `level`.
    std::int32_t find(std::int32_t column, std::int32_t row, float level, float perVoxel, std::int32_t radius) const;

private:
    std::size_t index(const std::int32_t column, const std::int32_t row) const {
        return static_cast<std::size_t>(row - mRow + 1) * static_cast<std::size_t>(getStride())
            + static_cast<std::size_t>(column - mColumn + 1);
    }

    std::int32_t mColumn = 0;
    std::int32_t mRow = 0;
    std::int32_t mAcross = 0;
    std::int32_t mRows = 0;
    std::vector<std::int32_t> mHeights;

    struct Layer {
        const FullLayers& mLayers;
        std::size_t mIndex;
    };

    std::optional<Layer> mFull;
};

std::int32_t HeightPatch::find(
    std::int32_t column,
    std::int32_t row,
    const float level,
    const float perVoxel,
    const std::int32_t radius
) const {
    column = std::clamp(column, mColumn, mColumn + mAcross - 1);
    row = std::clamp(row, mRow, mRow + mRows - 1);
    if (mFull) {
        return mFull->mLayers.getFloor(column, row, mFull->mIndex);
    }
    std::int32_t found = get(column, row);
    for (std::int32_t ring = 1; ring <= radius && found == sNoHeight; ++ring) {
        // Around the ring once: from the row of the middle on its far side up, and then side by side.
        std::int32_t across = ring;
        std::int32_t down = 1 - ring;
        float nearest = sFar;
        for (std::int32_t step = 0; step < 8 * ring; ++step) {
            if (covers(column + across, row + down)) {
                const std::int32_t height = get(column + across, row + down);
                const float distance = std::abs(static_cast<float>(height) * perVoxel - level);
                if (height != sNoHeight && distance < nearest) {
                    found = height;
                    nearest = distance;
                }
            }
            if (across == ring && down < ring) {
                ++down;
            } else if (down == ring && across > -ring) {
                --across;
            } else if (across == -ring && down > -ring) {
                --down;
            } else {
                ++across;
            }
        }
    }
    return found;
}

/// Some ground of the field, with its column.
struct Ground {
    std::int32_t mColumn = 0;
    std::int32_t mRow = 0;
    std::uint32_t mPlace = OpenField::sNone;
};

/// An edge while a polygon is cut anew.
struct Edge {
    std::int32_t mFrom;
    std::int32_t mTo;

    /// The triangle on each side of it, or one of the two below.
    std::int32_t mLeft;
    std::int32_t mRight;
};

/// No triangle yet, and none at all.
constexpr std::int32_t sUnknown = -1;
constexpr std::int32_t sOutside = -2;

/// Which of the edges a cut makes are held against those it has.
enum class Crossings : std::uint8_t {
    /// Those to a vertex as good as the one before it, where the two would be cut across each other.
    Ties,

    All,
};

/// Cuts a polygon with vertices in it into triangles, none of which has another vertex in its circle.
class Delaunay {
public:
    void start() { mPairCount = 0; }

    /// `hull` is the polygon's edge, by its places in `vertices`.
    void cut(std::span<const glm::vec3> vertices, std::span<const std::int32_t> hull, std::vector<Triangle>& triangles);

private:
    std::span<const glm::vec3> mVertices;
    std::vector<Edge> mEdges;
    std::int32_t mFaces = 0;

    static constexpr std::size_t sEdgesPerVertex = 10;
    static_assert(sVerticesMost * sEdgesPerVertex <= std::numeric_limits<std::uint16_t>::max());
    static_assert(sVerticesMost <= std::numeric_limits<std::int8_t>::max());

    // One entry per unordered pair. The edge number is one-based so zero means no edge.
    // The sign of the one-based third vertex identifies the direction it was chosen for.
    struct Pair {
        std::uint16_t mPlace;
        std::uint8_t mCount;
        std::int8_t mThird;
    };

    std::array<Pair, sVerticesMost*(sVerticesMost + 1) / 2> mPairs{};
    std::size_t mPairCount = 0;

    Pair& pairOf(const std::int32_t from, const std::int32_t to) {
        const auto high = static_cast<std::size_t>(std::max(from, to));
        assert(from >= 0);
        assert(to >= 0);
        assert(high < sVerticesMost);
        const auto index = high * (high + 1) / 2 + static_cast<std::size_t>(std::min(from, to));
        assert(index < mPairCount);
        return mPairs[index];
    }

    const glm::vec3& at(const std::int32_t vertex) const { return mVertices[static_cast<std::size_t>(vertex)]; }

    /// Cuts anew. Whether every triangle has its three edges: one that has not lies over others.
    bool connect(std::span<const std::int32_t> hull, Crossings crossings, std::vector<Triangle>& triangles);

    void add(std::int32_t from, std::int32_t to, std::int32_t left);

    /// Whether an edge between two vertices crosses one there is.
    bool isCrossed(std::int32_t from, std::int32_t to) const;

    /// Finds the triangle on a side of an edge that has none yet.
    void complete(std::size_t edge, Crossings crossings);

    /// Makes the triangle on the side of an edge from `from` to `to` the last one, where that is not known yet.
    static void setFace(Edge& edge, std::int32_t from, std::int32_t to, std::int32_t face);
};

void Delaunay::add(const std::int32_t from, const std::int32_t to, const std::int32_t left) {
    std::uint16_t& place = pairOf(from, to).mPlace;
    if (place != 0) {
        if (left != sOutside) {
            setFace(mEdges[place - 1], from, to, left);
        }
        return;
    }
    if (mEdges.size() >= mVertices.size() * sEdgesPerVertex) {
        Log(Debug::Warning) << "A polygon's detail has more than " << mEdges.size() << " edges";
        return;
    }
    mEdges.push_back({ .mFrom = from, .mTo = to, .mLeft = left, .mRight = sUnknown });
    place = static_cast<std::uint16_t>(mEdges.size());
}

bool Delaunay::isCrossed(const std::int32_t from, const std::int32_t to) const {
    return std::ranges::any_of(mEdges, [&](const Edge& edge) {
        if (edge.mFrom == from || edge.mFrom == to || edge.mTo == from || edge.mTo == to) {
            return false;
        }
        const glm::vec3& a = at(edge.mFrom);
        const glm::vec3& b = at(edge.mTo);
        const float toEnd = getArea(a, b, at(to));
        const float toBegin = getArea(a, b, at(from));
        if (!(toEnd * toBegin < 0.0f)) {
            return false;
        }
        const float ofA = getArea(at(from), at(to), a);
        return ofA * (ofA + toBegin - toEnd) < 0.0f;
    });
}

void Delaunay::setFace(Edge& edge, const std::int32_t from, const std::int32_t to, const std::int32_t face) {
    if (edge.mFrom == from && edge.mTo == to && edge.mLeft == sUnknown) {
        edge.mLeft = face;
    } else if (edge.mTo == from && edge.mFrom == to && edge.mRight == sUnknown) {
        edge.mRight = face;
    }
}

void Delaunay::complete(const std::size_t edge, const Crossings crossings) {
    std::int32_t from = mEdges[edge].mFrom;
    std::int32_t to = mEdges[edge].mTo;
    if (mEdges[edge].mLeft != sUnknown) {
        std::swap(from, to);
    }

    // Each cut appends one vertex. The choice over the old prefix stands unless an edge crossing
    // could have broken a tie, since the edges already present can change between cuts.
    Pair& previous = pairOf(from, to);
    std::optional<std::int32_t> best;
    std::optional<Circle> circle;
    bool independent = true;
    std::int32_t start = 0;
    if (crossings == Crossings::Ties && previous.mCount != 0 && (previous.mThird > 0) == (from < to)) {
        best = std::abs(previous.mThird) - 1;
        start = previous.mCount;
    }
    for (std::int32_t vertex = start; std::cmp_less(vertex, mVertices.size()); ++vertex) {
        if (vertex == from || vertex == to || !(getArea(at(from), at(to), at(vertex)) > 1e-5f)) {
            continue;
        }
        bool isTie = false;
        if (best.has_value()) {
            if (!circle) {
                circle = getCircleAround(at(from), at(to), at(*best));
            }
            const float distance = getDistance(circle->mCentre, at(vertex));
            constexpr float tolerance = 0.001f;
            if (distance > circle->mRadius * (1 + tolerance)) {
                continue;
            }
            isTie = !(distance < circle->mRadius * (1 - tolerance));
        }
        if (isTie || crossings == Crossings::All) {
            independent = false;
            if (isCrossed(from, vertex) || isCrossed(to, vertex)) {
                continue;
            }
        }
        best = vertex;
        circle.reset();
    }

    if (!best.has_value()) {
        setFace(mEdges[edge], from, to, sOutside);
        return;
    }
    if (independent) {
        previous.mCount = static_cast<std::uint8_t>(mVertices.size());
        previous.mThird = static_cast<std::int8_t>(from < to ? *best + 1 : -1 - *best);
    }
    setFace(mEdges[edge], from, to, mFaces);
    add(*best, from, mFaces);
    add(to, *best, mFaces);
    ++mFaces;
}

/// Gives a triangle the edge from `from` to `to`.
void addSide(Triangle& triangle, const std::int32_t from, const std::int32_t to) {
    if (triangle[0] == sUnknown) {
        triangle[0] = from;
        triangle[1] = to;
    } else if (triangle[0] == to) {
        triangle[2] = from;
    } else if (triangle[1] == from) {
        triangle[2] = to;
    }
}

bool isWhole(const Triangle& triangle) {
    return std::ranges::find(triangle, sUnknown) == triangle.end();
}

void Delaunay::cut(
    const std::span<const glm::vec3> vertices,
    const std::span<const std::int32_t> hull,
    std::vector<Triangle>& triangles
) {
    // The triangular layout appends the new pairs after all previous ones.
    const auto pairs = vertices.size() * (vertices.size() + 1) / 2;
    assert(mPairCount <= pairs);
    assert(pairs <= mPairs.size());
    std::fill_n(mPairs.data() + mPairCount, pairs - mPairCount, Pair{});
    mPairCount = pairs;
    mVertices = vertices;
    // Of four vertices on one circle two edges may each find the other diagonal, which nearly no polygon does. To hold
    // every edge against the rest costs the most of a cut, so only such a one is cut that way.
    if (connect(hull, Crossings::Ties, triangles) || connect(hull, Crossings::All, triangles)) {
        return;
    }
    Log(Debug::Verbose) << "Triangles of a polygon's detail were left without a corner";
    std::erase_if(triangles, [](const Triangle& triangle) { return !isWhole(triangle); });
}

bool Delaunay::connect(
    const std::span<const std::int32_t> hull,
    const Crossings crossings,
    std::vector<Triangle>& triangles
) {
    mEdges.clear();
    mFaces = 0;
    for (std::size_t i = 0, j = hull.size() - 1; i < hull.size(); j = i++) {
        add(hull[j], hull[i], sOutside);
    }
    for (std::size_t i = 0; i < mEdges.size(); ++i) {
        if (mEdges[i].mLeft == sUnknown) {
            complete(i, crossings);
        }
        if (mEdges[i].mRight == sUnknown) {
            complete(i, crossings);
        }
    }

    triangles.assign(static_cast<std::size_t>(mFaces), { sUnknown, sUnknown, sUnknown });
    for (const Edge& edge : mEdges) {
        pairOf(edge.mFrom, edge.mTo).mPlace = 0;
        if (edge.mRight >= 0) {
            addSide(triangles[static_cast<std::size_t>(edge.mRight)], edge.mFrom, edge.mTo);
        }
        if (edge.mLeft >= 0) {
            addSide(triangles[static_cast<std::size_t>(edge.mLeft)], edge.mTo, edge.mFrom);
        }
    }
    return std::ranges::all_of(triangles, isWhole);
}

/// A number from -1 to 1 for each sample, so that those of a grid do not all lie on one circle.
float getJitter(const std::size_t sample, const std::uint32_t factor) {
    return static_cast<float>((static_cast<std::uint32_t>(sample) * factor) & 0xffff) / 65535.0f * 2.0f - 1.0f;
}

/// Makes the detail of one polygon after another.
class DetailMaker {
public:
    DetailMaker(const PolygonMesh& mesh, const FieldShape& shape, const DetailSettings& settings)
        : mMesh(mesh)
        , mShape(shape)
        , mSettings(settings)
        , mPerSide(1.0f / shape.mCellSide)
        , mRadius(std::max(1, static_cast<std::int32_t>(std::ceil(settings.mEdgeErrorMost)))) {}

    template <class Field>
    void add(const Field& field, const std::size_t polygon, HeightDetail& into) {
        startPatch(polygon);
        takeHeights(field, polygon);
        addPolygon(polygon, into);
    }

private:
    const PolygonMesh& mMesh;
    const FieldShape& mShape;
    const DetailSettings& mSettings;
    const float mPerSide;

    /// How many columns around a place its height is looked for in.
    const std::int32_t mRadius;

    HeightPatch mPatch;
    std::vector<Ground> mGround;

    /// The polygon's corners, and then those the detail adds, from the border of the field and its bottom.
    std::vector<glm::vec3> mVertices;
    std::size_t mCornerCount = 0;

    /// The vertices along the polygon's edge, in order.
    std::vector<std::int32_t> mHull;
    std::vector<Triangle> mTriangles;
    std::vector<Samples> mSamples;
    Slopes mSlopes;
    Delaunay mDelaunay;

    std::span<const glm::vec3> getPolygon() const { return std::span(mVertices).first(mCornerCount); }

    const glm::vec3& at(const std::int32_t vertex) const { return mVertices[static_cast<std::size_t>(vertex)]; }

    /// The ground's height at a place in the field's units.
    /// The height of the ground at a place, or near it. None where the polygon has no ground so far around.
    std::optional<float> getHeight(const glm::vec3& at) const;

    /// Fills the patch with the heights of the ground under the polygon.
    void startPatch(std::size_t polygon);
    void takeHeights(const OpenField& field, std::size_t polygon);
    void takeHeights(const FullLayers& layers, std::size_t polygon);
    void addPolygon(std::size_t polygon, HeightDetail& into);

    /// The ground at the middle of the polygon, or as near to it as a walk from one of its corners gets.
    Ground findMiddle(const OpenField& field, std::span<const std::uint16_t> corners);

    /// Adds the vertices an edge takes to follow the ground, the same whichever polygon it is of.
    void cutEdge(std::size_t from, std::size_t to);
    void cutHull();
    void cutInside();
};

std::optional<float> DetailMaker::getHeight(const glm::vec3& at) const {
    const float voxel = mShape.mCellHeight;
    const auto column = static_cast<std::int32_t>(std::floor(at.x * mPerSide + 0.01f)) + mShape.mBorder;
    const auto row = static_cast<std::int32_t>(std::floor(at.z * mPerSide + 0.01f)) + mShape.mBorder;
    const std::int32_t height = mPatch.find(column, row, at.y, voxel, mRadius);
    return height == HeightPatch::sNoHeight ? std::nullopt : std::optional(static_cast<float>(height) * voxel);
}

Ground DetailMaker::findMiddle(const OpenField& field, const std::span<const std::uint16_t> corners) {
    Ground start;
    std::int32_t nearest = HeightPatch::sNoHeight;
    std::int32_t middleColumn = 0;
    std::int32_t middleRow = 0;
    // The column a corner begins, and then around it.
    constexpr std::array<std::array<std::int32_t, 2>, 9> around{ { { 0, 0 }, { -1, -1 }, { 0, -1 }, { 1, -1 }, { 1, 0 },
        { 1, 1 }, { 0, 1 }, { -1, 1 }, { -1, 0 } } };
    for (const std::uint16_t corner : corners) {
        const VoxelCorner& vertex = mMesh.mVertices[corner];
        middleColumn += vertex.mColumn;
        middleRow += vertex.mRow;
        for (const auto& [across, down] : around) {
            const std::int32_t column = vertex.mColumn + across + mShape.mBorder;
            const std::int32_t row = vertex.mRow + down + mShape.mBorder;
            if (nearest == 0 || !mPatch.covers(column, row)) {
                continue;
            }
            const std::size_t here = mShape.getColumn(column, row);
            for (std::uint32_t place = field.mColumns[here]; place < field.mColumns[here + 1]; ++place) {
                const std::int32_t distance = std::abs(vertex.mHeight - field.mFloors[place]);
                if (distance < nearest) {
                    nearest = distance;
                    start = { .mColumn = column, .mRow = row, .mPlace = place };
                }
            }
        }
    }
    assert(start.mPlace != OpenField::sNone);
    const auto count = static_cast<std::int32_t>(corners.size());
    middleColumn = middleColumn / count + mShape.mBorder;
    middleRow = middleRow / count + mShape.mBorder;

    // Depth first and straight at the middle, with a way back: an edge simplified may leave some ground of the polygon
    // out of a straight walk's reach.
    mPatch.clear(0);
    mGround.clear();
    mGround.push_back(start);
    std::array<std::size_t, sDirections> directions{ 0, 1, 2, 3 };
    while (true) {
        if (mGround.empty()) {
            Log(Debug::Verbose) << "No way leads over the ground to the middle of a polygon";
            break;
        }
        start = mGround.back();
        mGround.pop_back();
        if (start.mColumn == middleColumn && start.mRow == middleRow) {
            break;
        }
        std::size_t direct = middleColumn > start.mColumn ? 2 : 0;
        if (start.mColumn == middleColumn) {
            direct = middleRow > start.mRow ? 1 : 3;
        }
        // The last one in is the first to be walked.
        std::swap(directions[direct], directions[3]);
        for (const std::size_t direction : directions) {
            const std::uint32_t beside = field.mNeighbours[start.mPlace][direction];
            const std::int32_t column = start.mColumn + sAcross[direction];
            const std::int32_t row = start.mRow + sDown[direction];
            if (beside == OpenField::sNone || !mPatch.covers(column, row) || mPatch.get(column, row) != 0) {
                continue;
            }
            mPatch.at(column, row) = 1;
            mGround.push_back({ .mColumn = column, .mRow = row, .mPlace = beside });
        }
        std::swap(directions[direct], directions[3]);
    }
    return start;
}

void DetailMaker::startPatch(const std::size_t polygon) {
    const auto corners = mMesh.getCorners(polygon);
    const FieldShape& shape = mShape;
    std::int32_t firstColumn = shape.mAcross;
    std::int32_t lastColumn = 0;
    std::int32_t firstRow = shape.mRows;
    std::int32_t lastRow = 0;
    for (const std::uint16_t corner : corners) {
        const std::int32_t column = mMesh.mVertices[corner].mColumn;
        const std::int32_t row = mMesh.mVertices[corner].mRow;
        firstColumn = std::min(firstColumn, column);
        lastColumn = std::max(lastColumn, column);
        firstRow = std::min(firstRow, row);
        lastRow = std::max(lastRow, row);
    }
    firstColumn = std::max(0, firstColumn - 1);
    lastColumn = std::min(shape.mAcross, lastColumn + 1);
    firstRow = std::max(0, firstRow - 1);
    lastRow = std::min(shape.mRows, lastRow + 1);
    mPatch.start(firstColumn + mShape.mBorder, firstRow + mShape.mBorder, lastColumn - firstColumn, lastRow - firstRow);
}

void DetailMaker::takeHeights(const FullLayers& layers, const std::size_t polygon) {
    mPatch.useLayer(layers, static_cast<std::size_t>(mMesh.mRegions[polygon]) - 1);
}

void DetailMaker::takeHeights(const OpenField& field, const std::size_t polygon) {
    mPatch.clear(HeightPatch::sNoHeight);
    mGround.clear();
    // Of a polygon over several regions, any one's ground may lie over or under it.
    bool found = false;
    if (const std::uint16_t region = mMesh.mRegions[polygon]; region != 0) {
        // Each layer occurs at most once in a column. In deep stacks the next column usually
        // has the same layer at the same offset. Short scans cost less than checking this hint.
        constexpr std::uint32_t tryHintAt = 4;
        std::uint32_t hint = 0;
        const std::int32_t first = mPatch.getColumn();
        const std::int32_t last = first + mPatch.getAcross();
        const std::int32_t end = mPatch.getRow() + mPatch.getRows();
        for (std::int32_t row = mPatch.getRow(); row < end; ++row) {
            std::size_t here = mShape.getColumn(first, row);
            auto* const heights = &mPatch.at(first, row);
            for (std::int32_t column = first; column < last; ++column, ++here) {
                const std::uint32_t begin = field.mColumns[here];
                const std::uint32_t past = field.mColumns[here + 1];
                std::uint32_t place = begin;
                if (past - begin >= tryHintAt && hint < past - begin && field.mRegions[begin + hint] == region) {
                    place += hint;
                } else {
                    while (place < past && field.mRegions[place] != region) {
                        ++place;
                    }
                    if (place == past) {
                        continue;
                    }
                    hint = place - begin;
                }
                heights[column - first] = field.mFloors[place];
                found = true;
                if ((field.mEdges[place] & OpenField::sHasExit) != 0) {
                    mGround.push_back({ .mColumn = column, .mRow = row, .mPlace = place });
                }
            }
        }
    }
    if (!found) {
        const Ground middle = findMiddle(field, mMesh.getCorners(polygon));
        mPatch.clear(HeightPatch::sNoHeight);
        mPatch.at(middle.mColumn, middle.mRow) = field.mFloors[middle.mPlace];
        mGround.clear();
        mGround.push_back(middle);
    }

    // The rest from what is known, breadth first, so that no ground over or under the polygon is taken for its own.
    const auto* const neighbours = field.mNeighbours.data();
    const auto* const floors = field.mFloors.data();
    const auto stride = mPatch.getStride();
    const std::array<std::int32_t, sDirections> offsets{ -1, stride, 1, -stride };
    for (std::size_t i = 0; i < mGround.size(); ++i) {
        const Ground from = mGround[i];
        auto* const centre = &mPatch.at(from.mColumn, from.mRow);
        for (std::size_t direction = 0; direction < sDirections; ++direction) {
            auto& height = centre[offsets[direction]];
            if (height != HeightPatch::sNoHeight) {
                continue;
            }
            const std::uint32_t beside = neighbours[from.mPlace][direction];
            if (beside == OpenField::sNone) {
                continue;
            }
            height = floors[beside];
            mGround.push_back(
                { .mColumn = from.mColumn + sAcross[direction], .mRow = from.mRow + sDown[direction], .mPlace = beside }
            );
        }
    }
}

void DetailMaker::cutEdge(const std::size_t from, const std::size_t to) {
    glm::vec3 a = mVertices[from];
    glm::vec3 b = mVertices[to];
    const bool isTurned = std::abs(a.x - b.x) < 1e-6f ? a.z > b.z : a.x > b.x;
    if (isTurned) {
        std::swap(a, b);
    }
    const glm::vec3 line = b - a;
    const float length = std::sqrt(line.x * line.x + line.z * line.z);
    const std::size_t count = std::min(
        { 1 + static_cast<std::size_t>(std::floor(length / mSettings.mSampleDistance)), sEdgeSamplesMost - 1,
            sVerticesMost - 1 - mVertices.size() }
    );
    if (count == 0) {
        return;
    }
    std::array<glm::vec3, sEdgeSamplesMost> samples;
    for (std::size_t i = 0; i <= count; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(count);
        samples[i] = a + line * t;
        samples[i].y = getHeight(samples[i]).value_or(samples[i].y);
    }

    // Those it takes for no other to lie further off than the error, from both ends on.
    std::array<std::size_t, sEdgeSamplesMost> kept{ 0, count };
    std::size_t keptCount = 2;
    for (std::size_t i = 0; i + 1 < keptCount;) {
        float most = 0;
        std::size_t furthest = 0;
        for (std::size_t j = kept[i] + 1; j < kept[i + 1]; ++j) {
            const float distance = getDistanceToSlopeSquared(samples[j], samples[kept[i]], samples[kept[i + 1]]);
            if (distance > most) {
                most = distance;
                furthest = j;
            }
        }
        if (most > mSettings.mErrorMost * mSettings.mErrorMost) {
            const auto after = kept.begin() + static_cast<std::ptrdiff_t>(i) + 1;
            std::move_backward(
                after, kept.begin() + static_cast<std::ptrdiff_t>(keptCount),
                kept.begin() + static_cast<std::ptrdiff_t>(keptCount) + 1
            );
            *after = furthest;
            ++keptCount;
        } else {
            ++i;
        }
    }
    for (std::size_t i = 1; i + 1 < keptCount; ++i) {
        mHull.push_back(static_cast<std::int32_t>(mVertices.size()));
        mVertices.push_back(samples[kept[isTurned ? keptCount - 1 - i : i]]);
    }
}

/// Cuts the polygon into triangles from its edge alone, from the smallest ear on and then on the shorter side.
void DetailMaker::cutHull() {
    const std::size_t count = mHull.size();
    const auto place = [&](const std::size_t i) -> const glm::vec3& { return at(mHull[i]); };
    std::size_t left = 1;
    std::size_t right = count - 1;
    std::size_t start = 0;
    float least = sFar;
    for (std::size_t i = 0; i < count; ++i) {
        // One within an edge is no ear.
        if (std::cmp_greater_equal(mHull[i], mCornerCount)) {
            continue;
        }
        const std::size_t previous = (i + count - 1) % count;
        const std::size_t next = (i + 1) % count;
        const float around = getDistance(place(previous), place(i)) + getDistance(place(i), place(next))
            + getDistance(place(next), place(previous));
        if (around < least) {
            start = i;
            left = next;
            right = previous;
            least = around;
        }
    }
    mTriangles.push_back({ mHull[start], mHull[left], mHull[right] });
    while ((left + 1) % count != right) {
        const std::size_t nextLeft = (left + 1) % count;
        const std::size_t nextRight = (right + count - 1) % count;
        const float byLeft = getDistance(place(left), place(nextLeft)) + getDistance(place(nextLeft), place(right));
        const float byRight = getDistance(place(right), place(nextRight)) + getDistance(place(left), place(nextRight));
        if (byLeft < byRight) {
            mTriangles.push_back({ mHull[left], mHull[nextLeft], mHull[right] });
            left = nextLeft;
        } else {
            mTriangles.push_back({ mHull[left], mHull[nextRight], mHull[right] });
            right = nextRight;
        }
    }
}

/// Adds the sample furthest from the triangles, and cuts them anew, until none lies further off than the error.
void DetailMaker::cutInside() {
    const float distance = mSettings.mSampleDistance;
    const auto polygon = getPolygon();
    glm::vec3 least = polygon.front();
    glm::vec3 most = polygon.front();
    for (const glm::vec3& corner : polygon) {
        for (std::int32_t axis = 0; axis < 3; ++axis) {
            least[axis] = std::min(least[axis], corner[axis]);
            most[axis] = std::max(most[axis], corner[axis]);
        }
    }
    const auto firstRow = static_cast<std::int32_t>(std::floor(least.z / distance));
    const auto lastRow = static_cast<std::int32_t>(std::ceil(most.z / distance));
    const auto firstColumn = static_cast<std::int32_t>(std::floor(least.x / distance));
    const auto lastColumn = static_cast<std::int32_t>(std::ceil(most.x / distance));
    mSamples.clear();
    std::size_t number = 0;
    for (std::int32_t row = firstRow; row < lastRow; ++row) {
        for (std::int32_t column = firstColumn; column < lastColumn; ++column) {
            const glm::vec3 place(
                static_cast<float>(column) * distance, (most.y + least.y) * 0.5f, static_cast<float>(row) * distance
            );
            if (getDistanceToEdge(polygon, place) > -distance / 2) {
                continue;
            }
            const std::optional<float> height = getHeight(place);
            if (!height) {
                continue;
            }
            const float side = mShape.mCellSide;
            if (number % Samples::sCount == 0) {
                mSamples.emplace_back();
            }
            mSamples.back().add(
                number % Samples::sCount,
                glm::vec3(
                    place.x + getJitter(number, 0x8da6b343) * side * 0.1f, *height,
                    place.z + getJitter(number, 0xd8163841) * side * 0.1f
                )
            );
            ++number;
        }
    }
    if (mSamples.empty()) {
        return;
    }
    mSlopes.start(mVertices, mTriangles);
    mDelaunay.start();
    while (mVertices.size() < sVerticesMost) {
        Samples* furthest = nullptr;
        std::size_t at = 0;
        float mostError = 0.0f;
        for (Samples& samples : mSamples) {
            samples.update(mSlopes);
            for (std::size_t i = 0; i < Samples::sCount; ++i) {
                const float error = samples.mError[i];
                if (error != sFar && error > mostError) {
                    furthest = &samples;
                    at = i;
                    mostError = error;
                }
            }
        }
        if (furthest == nullptr || mostError <= mSettings.mErrorMost) {
            return;
        }
        furthest->mError[at] = -1;
        mVertices.emplace_back(furthest->mX[at], furthest->mY[at], furthest->mZ[at]);
        mDelaunay.cut(mVertices, mHull, mTriangles);
        mSlopes.update(mVertices, mTriangles);
    }
}

void DetailMaker::addPolygon(const std::size_t polygon, HeightDetail& into) {
    const FieldShape& shape = mShape;
    const auto corners = mMesh.getCorners(polygon);
    mVertices.clear();
    for (const std::uint16_t corner : corners) {
        const VoxelCorner& vertex = mMesh.mVertices[corner];
        mVertices.emplace_back(
            static_cast<float>(vertex.mColumn) * shape.mCellSide,
            static_cast<float>(vertex.mHeight) * shape.mCellHeight, static_cast<float>(vertex.mRow) * shape.mCellSide
        );
    }
    mCornerCount = mVertices.size();

    // The edges first and on their own, so that two polygons have the same heights along the one between them.
    mHull.clear();
    mTriangles.clear();
    for (std::size_t i = 0, j = mCornerCount - 1; i < mCornerCount; j = i++) {
        mHull.push_back(static_cast<std::int32_t>(j));
        if (mSettings.mSampleDistance > 0) {
            cutEdge(j, i);
        }
    }
    cutHull();
    if (mSettings.mSampleDistance > 0 && getThickness(getPolygon()) >= 2 * mSettings.mSampleDistance) {
        cutInside();
    }
    if (mTriangles.size() > sTrianglesMost) {
        Log(Debug::Warning) << "A polygon's detail has " << mTriangles.size() << " triangles, of which "
                            << sTrianglesMost << " are kept";
        mTriangles.resize(sTrianglesMost);
    }

    static_assert(sVerticesMost <= std::numeric_limits<std::uint8_t>::max());
    static_assert(sTrianglesMost <= std::numeric_limits<std::uint8_t>::max());
    into.mMeshes.push_back(
        { static_cast<std::uint8_t>(mVertices.size() - mCornerCount), static_cast<std::uint8_t>(mTriangles.size()) }
    );
    for (const glm::vec3& vertex : std::span(mVertices).subspan(mCornerCount)) {
        into.mVertices.push_back(vertex.x + into.mOrigin.x);
        into.mVertices.push_back(vertex.y + into.mOrigin.y);
        into.mVertices.push_back(vertex.z + into.mOrigin.z);
    }
    const auto isOnEdge = [&](const std::int32_t from, const std::int32_t to) {
        for (std::size_t i = 0, j = mHull.size() - 1; i < mHull.size(); j = i++) {
            if (mHull[j] == from && mHull[i] == to) {
                return true;
            }
        }
        return false;
    };
    for (const Triangle& triangle : mTriangles) {
        std::uint32_t edges = 0;
        for (std::size_t side = 0; side < triangle.size(); ++side) {
            into.mTriangles.push_back(static_cast<std::uint8_t>(triangle[side]));
            edges |= isOnEdge(triangle[side], triangle[(side + 1) % 3]) ? 1u << (2 * side) : 0u;
        }
        into.mTriangles.push_back(static_cast<std::uint8_t>(edges));
    }
}

template <class Field>
HeightDetail makeDetail(const PolygonMesh& mesh, const Field& field, const DetailSettings& settings) {
    HeightDetail detail;
    const FieldShape& shape = field.mShape;
    const float border = static_cast<float>(shape.mBorder) * shape.mCellSide;
    detail.mOrigin = shape.mLeast + glm::vec3(border, shape.mCellHeight, border);
    detail.mMeshes.reserve(mesh.getPolygonCount());
    DetailMaker maker(mesh, field.mShape, settings);
    for (std::size_t polygon = 0; polygon < mesh.getPolygonCount(); ++polygon) {
        maker.add(field, polygon, detail);
    }
    return detail;
}
} // namespace

HeightDetail addHeightDetail(const PolygonMesh& mesh, const OpenField& field, const DetailSettings& settings) {
    assert(field.mEdges.size() == field.getCount());
    return makeDetail(mesh, field, settings);
}

HeightDetail addHeightDetail(const PolygonMesh& mesh, const FullLayers& layers, const DetailSettings& settings) {
    return makeDetail(mesh, layers, settings);
}
} // namespace Nav
