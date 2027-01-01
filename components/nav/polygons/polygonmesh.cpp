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

#include "polygonmesh.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <optional>
#include <span>
#include <utility>
#include <vector>

#include <emmintrin.h>

#include <components/debug/debuglog.hpp>

#include "contours.hpp"
#include "cornergeometry.hpp"

namespace Nav {
namespace {
constexpr std::uint16_t sNone = PolygonMesh::sNone;

/// A polygon while the mesh is built.
struct Piece {
    std::array<std::uint16_t, PolygonMesh::sCornersMost + 2> mCorners;
    std::size_t mCount = 0;
    std::uint16_t mRegion = 0;
    std::uint8_t mArea = 0;
    std::uint64_t mEdgeMask = 0;

    std::span<const std::uint16_t> getCorners() const { return std::span(mCorners).first(mCount); }

    void prepareForMerge() {
        // The edge and its turn can now be read straight across the end of the ring.
        assert(mCount >= 3);
        assert(mCount <= PolygonMesh::sCornersMost);
        mCorners[mCount] = mCorners[0];
        mCorners[mCount + 1] = mCorners[1];
        // Hash an undirected edge to one bit. Collisions only cost another exact comparison.
        mEdgeMask = 0;
        for (std::size_t i = 0; i < mCount; ++i) {
            const auto [low, high] = std::minmax(mCorners[i], mCorners[i + 1]);
            const std::uint32_t hash = 5u * low + high;
            mEdgeMask |= std::uint64_t{ 1 } << (hash % 64);
        }
    }

    void appendAfter(const Piece& piece, const std::size_t corner) {
        assert(corner < piece.mCount);
        for (std::size_t i = getNext(corner, piece.mCount); i != corner; i = getNext(i, piece.mCount)) {
            mCorners[mCount++] = piece.mCorners[i];
        }
    }

    bool holds(const std::uint16_t vertex) const {
        return std::ranges::find(getCorners(), vertex) != getCorners().end();
    }
};

/// The mesh's corners, each once.
class Vertices {
public:
    explicit Vertices(const std::size_t most)
        : mFirst(sBuckets, sNone) {
        mPlaces.reserve(most);
        mNext.reserve(most);
        mUnneeded.reserve(most);
    }

    std::size_t getCount() const { return mPlaces.size(); }

    const ContourCorner& get(const std::uint16_t vertex) const { return mPlaces[vertex]; }

    /// The place of `corner`, one within two voxels of its height being the same.
    std::uint16_t add(const ContourCorner& corner);

    /// Whether no polygon needs it a corner.
    bool isUnneeded(const std::uint16_t vertex) const { return mUnneeded[vertex]; }

    /// Takes one out, after which those that follow are one place further to the front, and none can be added.
    void remove(std::uint16_t vertex);

private:
    static constexpr std::size_t sBuckets = 1 << 12;

    std::vector<ContourCorner> mPlaces;
    std::vector<bool> mUnneeded;

    /// The last corner of each bucket, and the one before each.
    std::vector<std::uint16_t> mFirst;
    std::vector<std::uint16_t> mNext;
};

std::uint16_t Vertices::add(const ContourCorner& corner) {
    const std::uint32_t hash = 0x8da6b343 * static_cast<std::uint32_t>(corner.mColumn)
        + 0xcb1ab31f * static_cast<std::uint32_t>(corner.mRow);
    std::uint16_t& first = mFirst[hash % sBuckets];
    for (std::uint16_t vertex = first; vertex != sNone; vertex = mNext[vertex]) {
        if (isSamePlace(mPlaces[vertex], corner) && std::abs(mPlaces[vertex].mHeight - corner.mHeight) <= 2) {
            mUnneeded[vertex] = mUnneeded[vertex] || corner.mOnBorder;
            return vertex;
        }
    }
    const auto added = static_cast<std::uint16_t>(mPlaces.size());
    mPlaces.push_back(corner);
    mUnneeded.push_back(corner.mOnBorder);
    mNext.push_back(first);
    first = added;
    return added;
}

void Vertices::remove(const std::uint16_t vertex) {
    mPlaces.erase(mPlaces.begin() + vertex);
    mUnneeded.erase(mUnneeded.begin() + vertex);
}

/// What is left of a polygon as triangles are cut off it.
struct RingCorner {
    std::size_t mCorner = 0;

    /// Whether it can be cut off, with those beside it.
    bool mIsEar = false;
};

/// `crosses` or `touches`.
using Meets = bool (*)(const ContourCorner&, const ContourCorner&, const ContourCorner&, const ContourCorner&);

/// Cuts a polygon into triangles, the one with the shortest cut first.
class Triangulation {
public:
    /// Three a triangle: places in `corners`. As many as could be cut where the polygon crosses itself.
    const std::vector<std::size_t>& cut(std::span<const ContourCorner> corners);

private:
    std::span<const ContourCorner> mCorners;
    std::vector<RingCorner> mRing;
    std::vector<std::size_t> mTriangles;

    const ContourCorner& at(const std::size_t i) const { return mCorners[mRing[i].mCorner]; }

    std::size_t after(const std::size_t i) const { return getNext(i, mRing.size()); }

    std::size_t before(const std::size_t i) const { return getPrevious(i, mRing.size()); }

    /// Whether a line between two of the corners meets no edge that has neither at an end.
    bool isClear(std::size_t from, std::size_t to, Meets meets) const;

    /// Whether a line between two of them runs inside the polygon.
    bool isDiagonal(std::size_t from, std::size_t to) const;

    /// As `isDiagonal`, for a polygon with edges that lie on each other: along one is inside.
    bool isLooseDiagonal(std::size_t from, std::size_t to) const;

    /// The corner before the ear with the shortest cut.
    std::optional<std::size_t> findEar() const;
    std::optional<std::size_t> findLooseEar() const;
    void addTriangle(std::size_t a, std::size_t b, std::size_t c);
};

bool Triangulation::isClear(const std::size_t from, const std::size_t to, const Meets meets) const {
    const ContourCorner& a = at(from);
    const ContourCorner& b = at(to);
    for (std::size_t i = 0; i < mRing.size(); ++i) {
        const std::size_t next = after(i);
        if (i == from || next == from || i == to || next == to) {
            continue;
        }
        const ContourCorner& c = at(i);
        const ContourCorner& d = at(next);
        if (isSamePlace(a, c) || isSamePlace(b, c) || isSamePlace(a, d) || isSamePlace(b, d)) {
            continue;
        }
        if (meets(a, b, c, d)) {
            return false;
        }
    }
    return true;
}

bool Triangulation::isDiagonal(const std::size_t from, const std::size_t to) const {
    // From both ends: a corner that a hole is joined at stands twice in the ring, and only one of the two sees the
    // line.
    return isInCone(at(before(from)), at(from), at(after(from)), at(to))
        && isInCone(at(before(to)), at(to), at(after(to)), at(from)) && isClear(from, to, touches);
}

bool Triangulation::isLooseDiagonal(const std::size_t from, const std::size_t to) const {
    const ContourCorner& previous = at(before(from));
    const ContourCorner& corner = at(from);
    const ContourCorner& next = at(after(from));
    const bool isInside = isLeftOrOn(previous, corner, next)
        ? isLeftOrOn(corner, at(to), previous) && isLeftOrOn(at(to), corner, next)
        : !(isLeftOrOn(corner, at(to), next) && isLeftOrOn(at(to), corner, previous));
    return isInside && isClear(from, to, crosses);
}

std::int32_t getLengthSquared(const ContourCorner& a, const ContourCorner& b) {
    const std::int32_t across = b.mColumn - a.mColumn;
    const std::int32_t down = b.mRow - a.mRow;
    return across * across + down * down;
}

std::optional<std::size_t> Triangulation::findEar() const {
    std::optional<std::size_t> found;
    std::int32_t shortest = 0;
    for (std::size_t i = 0; i < mRing.size(); ++i) {
        if (!mRing[after(i)].mIsEar) {
            continue;
        }
        const std::int32_t length = getLengthSquared(at(i), at(after(after(i))));
        if (!found.has_value() || length < shortest) {
            shortest = length;
            found = i;
        }
    }
    return found;
}

std::optional<std::size_t> Triangulation::findLooseEar() const {
    std::optional<std::size_t> found;
    std::int32_t shortest = 0;
    for (std::size_t i = 0; i < mRing.size(); ++i) {
        const std::size_t past = after(after(i));
        if (!isLooseDiagonal(i, past)) {
            continue;
        }
        // To one past the cut, which is Recast's choice: which of the ears goes first matters to no one else.
        const std::int32_t length = getLengthSquared(at(i), at(after(past)));
        if (!found.has_value() || length < shortest) {
            shortest = length;
            found = i;
        }
    }
    return found;
}

void Triangulation::addTriangle(const std::size_t a, const std::size_t b, const std::size_t c) {
    mTriangles.insert(mTriangles.end(), { mRing[a].mCorner, mRing[b].mCorner, mRing[c].mCorner });
}

const std::vector<std::size_t>& Triangulation::cut(const std::span<const ContourCorner> corners) {
    mCorners = corners;
    mTriangles.clear();
    mRing.clear();
    if (corners.size() < 3) {
        return mTriangles;
    }
    for (std::size_t i = 0; i < corners.size(); ++i) {
        mRing.push_back({ .mCorner = i });
    }
    for (std::size_t i = 0; i < mRing.size(); ++i) {
        const std::size_t ear = after(i);
        mRing[ear].mIsEar = isDiagonal(i, after(ear));
    }
    while (mRing.size() > 3) {
        std::optional<std::size_t> found = findEar();
        if (!found.has_value()) {
            // Holes joined to an outline leave edges on each other, and so may a contour simplified too far.
            found = findLooseEar();
        }
        if (!found.has_value()) {
            Log(Debug::Verbose) << "A polygon that crosses itself is cut to its first " << mTriangles.size() / 3
                                << " triangles";
            return mTriangles;
        }
        std::size_t ear = after(*found);
        addTriangle(*found, ear, after(ear));
        mRing.erase(mRing.begin() + static_cast<std::ptrdiff_t>(ear));
        if (ear == mRing.size()) {
            ear = 0;
        }
        const std::size_t previous = before(ear);
        mRing[previous].mIsEar = isDiagonal(before(previous), ear);
        mRing[ear].mIsEar = isDiagonal(previous, after(ear));
    }
    addTriangle(0, 1, 2);
    return mTriangles;
}

/// The edge two polygons have in common, by its first corner in each.
struct CommonEdge {
    std::size_t mInFirst = 0;
    std::size_t mInSecond = 0;
};

std::optional<CommonEdge> findCommonEdge(const Piece& a, const Piece& b) {
    const auto corners = std::bit_cast<__m128i>(b.mCorners);
    const auto matches = [corners](const std::uint16_t vertex) {
        const __m128i value = _mm_set1_epi16(std::bit_cast<std::int16_t>(vertex));
        return static_cast<std::uint32_t>(_mm_movemask_epi8(_mm_cmpeq_epi16(corners, value)));
    };
    // Each corner has two bits. Match consecutive corners in either direction, including the closing edge.
    const auto used = (1u << (2 * b.mCount)) - 1;
    auto to = matches(a.mCorners[0]);
    // A folded contour may share several edges. Keep the last of a and the first of b.
    for (std::size_t i = a.mCount; i > 0; --i) {
        const auto from = matches(a.mCorners[i - 1]);
        const auto both = ((from & (to >> 2)) | (to & (from >> 2))) & used;
        if (both != 0) {
            return CommonEdge{ .mInFirst = i - 1, .mInSecond = static_cast<std::size_t>(std::countr_zero(both) / 2) };
        }
        to = from;
    }
    return std::nullopt;
}

/// Whether the corner after the first of an edge both polygons have stays convex where they become one.
bool staysConvex(
    const Vertices& vertices,
    const Piece& a,
    const std::size_t inA,
    const Piece& b,
    const std::size_t inB
) {
    return isLeft(
        vertices.get(a.mCorners[getPrevious(inA, a.mCount)]), vertices.get(a.mCorners[inA]),
        vertices.get(b.mCorners[inB + 2])
    );
}

/// Two polygons that can become one.
struct Merge {
    std::size_t mFirst = 0;
    std::size_t mSecond = 0;
    CommonEdge mEdge;
};

/// Those with the longest edge between them.
std::optional<Merge> findMerge(
    const Vertices& vertices,
    const std::vector<Piece>& pieces,
    const std::size_t cornersMost
) {
    std::optional<Merge> found;
    std::int32_t longest = 0;
    for (std::size_t i = 0; i + 1 < pieces.size(); ++i) {
        for (std::size_t j = i + 1; j < pieces.size(); ++j) {
            const Piece& a = pieces[i];
            const Piece& b = pieces[j];
            if ((a.mEdgeMask & b.mEdgeMask) == 0 || a.mCount + b.mCount - 2 > cornersMost) {
                continue;
            }
            const std::optional<CommonEdge> edge = findCommonEdge(a, b);
            if (!edge.has_value() || !staysConvex(vertices, a, edge->mInFirst, b, edge->mInSecond)
                || !staysConvex(vertices, b, edge->mInSecond, a, edge->mInFirst)) {
                continue;
            }
            const std::int32_t length = getLengthSquared(
                vertices.get(a.mCorners[edge->mInFirst]), vertices.get(a.mCorners[edge->mInFirst + 1])
            );
            if (length > longest) {
                longest = length;
                found = Merge{ .mFirst = i, .mSecond = j, .mEdge = *edge };
            }
        }
    }
    return found;
}

/// Makes one of those of `pieces` that stay convex with `cornersMost` corners at most.
void mergePieces(const Vertices& vertices, const std::size_t cornersMost, std::vector<Piece>& pieces) {
    if (cornersMost <= 3 || pieces.size() < 2) {
        return;
    }
    for (Piece& piece : pieces) {
        piece.prepareForMerge();
    }
    while (const std::optional<Merge> merge = findMerge(vertices, pieces, cornersMost)) {
        Piece& first = pieces[merge->mFirst];
        Piece& second = pieces[merge->mSecond];
        Piece merged{ .mCorners = {},
            .mRegion = first.mRegion == second.mRegion ? first.mRegion : std::uint16_t{ 0 },
            .mArea = first.mArea };
        merged.appendAfter(first, merge->mEdge.mInFirst);
        merged.appendAfter(second, merge->mEdge.mInSecond);
        merged.prepareForMerge();
        first = merged;
        second = pieces.back();
        pieces.pop_back();
    }
}

/// Whether the polygons around `vertex` make one without it: they have more than two edges elsewhere, and no gap
/// between them.
bool canRemove(const std::vector<Piece>& pieces, const std::uint16_t vertex) {
    std::size_t edges = 0;
    for (const Piece& piece : pieces) {
        const auto count = static_cast<std::size_t>(std::ranges::count(piece.getCorners(), vertex));
        if (count != 0) {
            edges += piece.mCount - (count + 1);
        }
    }
    if (edges <= 2) {
        return false;
    }

    /// An edge from the vertex, and how many polygons have it.
    struct Spoke {
        std::uint16_t mTo;
        std::int32_t mCount;
    };

    std::vector<Spoke> spokes;
    for (const Piece& piece : pieces) {
        for (std::size_t i = 0; i < piece.mCount; ++i) {
            const std::uint16_t corner = piece.mCorners[i];
            const std::uint16_t previous = piece.mCorners[getPrevious(i, piece.mCount)];
            if (corner != vertex && previous != vertex) {
                continue;
            }
            const std::uint16_t to = previous == vertex ? corner : previous;
            const auto found = std::ranges::find(spokes, to, &Spoke::mTo);
            if (found == spokes.end()) {
                spokes.push_back({ .mTo = to, .mCount = 1 });
            } else {
                ++found->mCount;
            }
        }
    }
    return std::ranges::count_if(spokes, [](const Spoke& spoke) { return spoke.mCount < 2; }) <= 2;
}

/// An edge of the hole a vertex leaves, with what the polygon was that had it.
struct HoleEdge {
    std::uint16_t mFrom = 0;
    std::uint16_t mTo = 0;
    std::uint16_t mRegion = 0;
    std::uint8_t mArea = 0;
};

/// Takes the polygons at `vertex` out of `pieces`, and gives their edges that do not touch it.
std::vector<HoleEdge> takeOut(std::vector<Piece>& pieces, const std::uint16_t vertex) {
    std::vector<HoleEdge> edges;
    for (std::size_t i = 0; i < pieces.size();) {
        const Piece& piece = pieces[i];
        if (!piece.holds(vertex)) {
            ++i;
            continue;
        }
        for (std::size_t j = 0; j < piece.mCount; ++j) {
            const std::uint16_t from = piece.mCorners[getPrevious(j, piece.mCount)];
            const std::uint16_t to = piece.mCorners[j];
            if (from != vertex && to != vertex) {
                edges.push_back({ .mFrom = from, .mTo = to, .mRegion = piece.mRegion, .mArea = piece.mArea });
            }
        }
        pieces[i] = pieces.back();
        pieces.pop_back();
    }
    return edges;
}

/// A corner of a hole, with the region and the area of the edge it came with.
struct HoleCorner {
    std::uint16_t mVertex = 0;
    std::uint16_t mRegion = 0;
    std::uint8_t mArea = 0;
};

/// The corners of the hole in order, as far as `edges` follow each other.
std::vector<HoleCorner> orderHole(std::vector<HoleEdge> edges) {
    std::vector<HoleCorner> hole{
        { .mVertex = edges.front().mFrom, .mRegion = edges.front().mRegion, .mArea = edges.front().mArea }
    };
    for (bool found = true; found && !edges.empty();) {
        found = false;
        for (std::size_t i = 0; i < edges.size();) {
            const HoleEdge edge = edges[i];
            if (hole.front().mVertex == edge.mTo) {
                hole.insert(hole.begin(), { .mVertex = edge.mFrom, .mRegion = edge.mRegion, .mArea = edge.mArea });
            } else if (hole.back().mVertex == edge.mFrom) {
                hole.push_back({ .mVertex = edge.mTo, .mRegion = edge.mRegion, .mArea = edge.mArea });
            } else {
                ++i;
                continue;
            }
            edges[i] = edges.back();
            edges.pop_back();
            found = true;
        }
    }
    return hole;
}

/// Takes `vertex` out of the mesh, and fills what the polygons at it leave.
void removeVertex(
    const std::uint16_t vertex,
    const std::size_t cornersMost,
    Triangulation& triangulation,
    Vertices& vertices,
    std::vector<Piece>& pieces
) {
    std::vector<HoleEdge> edges = takeOut(pieces, vertex);
    vertices.remove(vertex);
    for (Piece& piece : pieces) {
        for (std::uint16_t& corner : std::span(piece.mCorners).first(piece.mCount)) {
            corner -= corner > vertex ? 1 : 0;
        }
    }
    for (HoleEdge& edge : edges) {
        edge.mFrom -= edge.mFrom > vertex ? 1 : 0;
        edge.mTo -= edge.mTo > vertex ? 1 : 0;
    }
    if (edges.empty()) {
        return;
    }
    const std::vector<HoleCorner> hole = orderHole(std::move(edges));
    std::vector<ContourCorner> corners;
    corners.reserve(hole.size());
    for (const HoleCorner& corner : hole) {
        corners.push_back(vertices.get(corner.mVertex));
    }

    std::vector<Piece> filling;
    const std::vector<std::size_t>& triangles = triangulation.cut(corners);
    for (std::size_t i = 0; i < triangles.size(); i += 3) {
        const HoleCorner& a = hole[triangles[i]];
        const HoleCorner& b = hole[triangles[i + 1]];
        const HoleCorner& c = hole[triangles[i + 2]];
        const bool isOne = a.mRegion == b.mRegion && b.mRegion == c.mRegion;
        filling.push_back(
            { .mCorners = { a.mVertex, b.mVertex, c.mVertex },
                .mCount = 3,
                .mRegion = isOne ? a.mRegion : std::uint16_t{ 0 },
                .mArea = a.mArea }
        );
    }
    mergePieces(vertices, cornersMost, filling);
    pieces.insert(pieces.end(), filling.begin(), filling.end());
}

/// Fills in what lies past each edge of the polygons of `mesh`. After Eric Lengyel's "Building an Edge List for an
/// Arbitrary Mesh".
void joinPolygons(PolygonMesh& mesh) {
    struct Edge {
        std::uint16_t mTo;
        std::uint16_t mPolygon;
        std::uint16_t mSide;
        bool mIsJoined;

        /// The edge before it from the same corner.
        std::uint32_t mNext;
    };

    constexpr std::uint32_t none = 0xffffffff;
    std::vector<std::uint32_t> last(mesh.mVertices.size(), none);
    std::vector<Edge> edges;
    edges.reserve(3 * mesh.getPolygonCount());
    for (std::size_t polygon = 0; polygon < mesh.getPolygonCount(); ++polygon) {
        const auto corners = mesh.getCorners(polygon);
        for (std::size_t side = 0; side < corners.size(); ++side) {
            const std::uint16_t from = corners[side];
            const std::uint16_t to = corners[getNext(side, corners.size())];
            if (from < to) {
                edges.push_back(
                    { .mTo = to,
                        .mPolygon = static_cast<std::uint16_t>(polygon),
                        .mSide = static_cast<std::uint16_t>(side),
                        .mIsJoined = false,
                        .mNext = last[from] }
                );
                last[from] = static_cast<std::uint32_t>(edges.size() - 1);
            }
        }
    }
    for (std::size_t polygon = 0; polygon < mesh.getPolygonCount(); ++polygon) {
        const auto corners = mesh.getCorners(polygon);
        for (std::size_t side = 0; side < corners.size(); ++side) {
            const std::uint16_t from = corners[side];
            const std::uint16_t to = corners[getNext(side, corners.size())];
            if (from <= to) {
                continue;
            }
            for (std::uint32_t i = last[to]; i != none; i = edges[i].mNext) {
                Edge& edge = edges[i];
                if (edge.mTo != from || edge.mIsJoined) {
                    continue;
                }
                if (edge.mPolygon == polygon) {
                    break;
                }
                edge.mIsJoined = true;
                const std::size_t past = PolygonMesh::sCornersMost;
                mesh.mPolygons[polygon * PolygonMesh::sPolygonSize + past + side] = edge.mPolygon;
                mesh.mPolygons[edge.mPolygon * PolygonMesh::sPolygonSize + past + edge.mSide]
                    = static_cast<std::uint16_t>(polygon);
                break;
            }
        }
    }
}

/// Marks the edges with no neighbour that lie on the tile's own.
void markTileEdges(const Contours& contours, const Vertices& vertices, PolygonMesh& mesh) {
    for (std::size_t polygon = 0; polygon < mesh.getPolygonCount(); ++polygon) {
        const auto corners = mesh.getCorners(polygon);
        for (std::size_t side = 0; side < corners.size(); ++side) {
            std::uint16_t& past
                = mesh.mPolygons[polygon * PolygonMesh::sPolygonSize + PolygonMesh::sCornersMost + side];
            if (past != sNone) {
                continue;
            }
            const ContourCorner& a = vertices.get(corners[side]);
            const ContourCorner& b = vertices.get(corners[getNext(side, corners.size())]);
            if (a.mColumn == 0 && b.mColumn == 0) {
                past = PolygonMesh::sTileEdge;
            } else if (a.mRow == contours.mRows && b.mRow == contours.mRows) {
                past = PolygonMesh::sTileEdge | 1;
            } else if (a.mColumn == contours.mAcross && b.mColumn == contours.mAcross) {
                past = PolygonMesh::sTileEdge | 2;
            } else if (a.mRow == 0 && b.mRow == 0) {
                past = PolygonMesh::sTileEdge | 3;
            }
        }
    }
}
} // namespace

std::span<const std::uint16_t> PolygonMesh::getCorners(const std::size_t polygon) const {
    const auto corners = std::span(mPolygons).subspan(polygon * sPolygonSize, sCornersMost);
    return corners.first(static_cast<std::size_t>(std::ranges::find(corners, sNone) - corners.begin()));
}

std::optional<PolygonMesh> buildPolygonMesh(const Contours& contours, const std::size_t cornersMost) {
    assert(cornersMost >= 3);
    assert(cornersMost <= PolygonMesh::sCornersMost);

    std::size_t cornerCount = 0;
    for (const Contour& contour : contours.mContours) {
        cornerCount += contour.mCount;
    }
    if (cornerCount >= sNone - 1) {
        return std::nullopt;
    }

    Vertices vertices(cornerCount);
    Triangulation triangulation;
    std::vector<std::uint16_t> places;
    std::vector<Piece> ofContour;
    std::vector<Piece> pieces;
    for (const Contour& contour : contours.mContours) {
        if (contour.mCount == 0) {
            continue;
        }
        const auto corners = contours.getCorners(contour);
        places.clear();
        for (const ContourCorner& corner : corners) {
            places.push_back(vertices.add(corner));
        }
        const std::vector<std::size_t>& triangles = triangulation.cut(corners);
        ofContour.clear();
        for (std::size_t i = 0; i < triangles.size(); i += 3) {
            ofContour.push_back(
                { .mCorners = { places[triangles[i]], places[triangles[i + 1]], places[triangles[i + 2]] },
                    .mCount = 3,
                    .mRegion = contour.mRegion,
                    .mArea = contour.mArea }
            );
        }
        mergePieces(vertices, cornersMost, ofContour);
        pieces.insert(pieces.end(), ofContour.begin(), ofContour.end());
    }

    for (std::size_t i = 0; i < vertices.getCount();) {
        const auto vertex = static_cast<std::uint16_t>(i);
        if (vertices.isUnneeded(vertex) && canRemove(pieces, vertex)) {
            removeVertex(vertex, cornersMost, triangulation, vertices, pieces);
        } else {
            ++i;
        }
    }

    PolygonMesh mesh;
    mesh.mVertices.reserve(vertices.getCount());
    for (std::size_t i = 0; i < vertices.getCount(); ++i) {
        const ContourCorner& corner = vertices.get(static_cast<std::uint16_t>(i));
        mesh.mVertices.push_back(
            { .mColumn = static_cast<std::uint16_t>(corner.mColumn),
                .mRow = static_cast<std::uint16_t>(corner.mRow),
                .mHeight = corner.mHeight }
        );
    }
    mesh.mPolygons.assign(pieces.size() * PolygonMesh::sPolygonSize, sNone);
    mesh.mRegions.reserve(pieces.size());
    mesh.mAreas.reserve(pieces.size());
    for (std::size_t i = 0; i < pieces.size(); ++i) {
        std::ranges::copy(
            pieces[i].getCorners(), mesh.mPolygons.begin() + static_cast<std::ptrdiff_t>(i * PolygonMesh::sPolygonSize)
        );
        mesh.mRegions.push_back(pieces[i].mRegion);
        mesh.mAreas.push_back(pieces[i].mArea);
    }
    joinPolygons(mesh);
    if (contours.mBorder > 0) {
        markTileEdges(contours, vertices, mesh);
    }
    return mesh;
}
} // namespace Nav
