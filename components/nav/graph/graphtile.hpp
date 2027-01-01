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
// This is an altered version of Detour (github.com/recastnavigation/recastnavigation), and not the original.

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <tuple>
#include <vector>

#include <glm/vec3.hpp>
#include <osg/Vec2i>

#include <components/nav/types/areatype.hpp>
#include <components/nav/types/flags.hpp>
#include <components/nav/types/voxelcorner.hpp>

#include "polygonref.hpp"
#include "side.hpp"

/// The places from the first to the last, both among them. None where the last is before the first.
struct GraphArea {
    osg::Vec2i mFirst{ 0, 0 };
    osg::Vec2i mLast{ -1, -1 };

    bool contains(const osg::Vec2i& place) const {
        return mFirst.x() <= place.x() && place.x() <= mLast.x() && mFirst.y() <= place.y() && place.y() <= mLast.y();
    }
};

namespace Nav {
/// A way from one place to another that the ground does not show: one way, and searched as a polygon of two corners.
struct GraphConnection {
    glm::vec3 mStart;
    glm::vec3 mEnd;
    AreaType mArea = AreaType_null;

    /// The places of the tiles that may have the ground its start stands on, and its end.
    GraphArea mStartTiles;
    GraphArea mEndTiles;
};

/// How much of a connection is seen from the ground an end may stand on. The better is the lesser.
enum class LandingSight : std::uint8_t {
    /// The end, and the way on where the ground is further off than a walker's touch.
    Whole,

    /// The end alone, from further off than a walker's touch: no ground to stand on, nor is any behind it.
    EndOnly,

    /// Nothing, and a walker touches the end from it.
    None,
};

/// The ground a tile has for an end of a connection.
struct GraphLanding {
    glm::vec3 mEnd;

    /// The connection's other end.
    glm::vec3 mOther;
    AreaType mArea = AreaType_null;
    LandingSight mSight = LandingSight::None;
    std::uint32_t mPolygon = 0;
    glm::vec3 mPlace{};
    float mDistanceSquared = 0;

    /// What tells it from the tile's others.
    auto getKey() const { return std::tuple(mEnd.x, mEnd.y, mEnd.z, mOther.x, mOther.y, mOther.z, mArea); }

    /// Whether the end stands on this and not on `other`: on ground it sees before any it does not, and on the nearer.
    bool isBetterThan(const GraphLanding& other) const {
        const bool isHidden = mSight == LandingSight::None;
        const bool isOtherHidden = other.mSight == LandingSight::None;
        return isHidden != isOtherHidden ? isOtherHidden : mDistanceSquared < other.mDistanceSquared;
    }
};

/// What a `GraphTile` is made of: a tile's polygons as they are stored, with no more than its indices can name.
struct GraphTileSource {
    /// The tile's place among the tiles.
    osg::Vec2i mPlace;

    /// The box it lies in.
    glm::vec3 mMin;
    glm::vec3 mMax;

    /// Of the voxels `mVertices` are told in.
    float mCellSize = 0;
    float mCellHeight = 0;

    /// How high its walkers step, and how far across from a connection's end they may step on it.
    float mClimb = 0;
    float mLinkReach = 0;

    /// In voxels, from `mMin`.
    std::span<const VoxelCorner> mVertices;

    /// `2 * GraphPolygon::sCornersMost` a polygon: its vertices, 0xffff after the last, then what lies past each edge.
    /// That is another polygon, or 0xffff for a wall, or 0x8000 and a border of the tile's: towards lesser x, greater
    /// z, greater x or lesser z.
    std::span<const std::uint16_t> mPolygons;

    /// An `AreaType` a polygon.
    std::span<const std::uint8_t> mAreas;

    /// Offset of the polygon corners used for the detail bounds, before placing the tile.
    glm::vec3 mDetailOrigin{};

    /// Additional vertices and triangles per polygon, in order.
    std::span<const std::array<std::uint8_t, 2>> mDetails;

    /// From `mMin` across, and their height as it is.
    std::span<const float> mDetailVertices;

    /// Four a triangle: its corners among the polygon's detail vertices, then two bits an edge, the lower of them set
    /// where the edge is the polygon's.
    std::span<const std::uint8_t> mDetailTriangles;

    /// Those the tile may have the ground for that they start on.
    std::span<const GraphConnection> mConnections;
};

/// Marks the end of a polygon's links.
inline constexpr std::uint32_t sNoLink = 0xffffffff;

struct GraphPolygon {
    static constexpr std::size_t sCornersMost = 6;

    /// What is past an edge nothing leads over.
    static constexpr std::uint16_t sWall = 0xffff;

    /// With a side of the tile, what is past an edge on its border.
    static constexpr std::uint16_t sBorder = 0x8000;

    std::uint32_t mFirstLink = sNoLink;
    std::array<std::uint16_t, sCornersMost> mVertices{};

    /// What lies past the edge from each corner to the next: a polygon of the tile's, `sBorder` and a side, or `sWall`.
    std::array<std::uint16_t, sCornersMost> mPast{};
    Flags mFlags = Flag_none;
    std::uint8_t mArea = AreaType_null;
    std::uint8_t mCorners = 0;

    /// Whether it stands for a `GraphConnection`: from its first corner to its second.
    bool isConnection() const { return mCorners == 2; }

    bool isOnBorder(const std::size_t edge) const { return mPast[edge] != sWall && (mPast[edge] & sBorder) != 0; }

    std::uint8_t getSide(const std::size_t edge) const { return static_cast<std::uint8_t>(mPast[edge] & 0xff); }
};

/// From one polygon to another.
struct GraphLink {
    /// The edge of a link to a connection, which leaves by none.
    static constexpr std::uint8_t sNoEdge = 0xff;

    PolygonRef mTo = PolygonRef::None;

    /// The polygon's next link.
    std::uint32_t mNext = sNoLink;

    /// The edge it leaves by, or of a connection the end.
    std::uint8_t mEdge = sNoEdge;

    /// The side of the tile whose border it leaves over.
    std::uint8_t mSide = sNoSide;

    /// What part of the edge it leaves by, in 255ths.
    std::uint8_t mBegin = 0;
    std::uint8_t mEnd = 255;
};

/// What tells a polygon's height, more finely than its corners.
struct GraphDetail {
    std::uint32_t mFirstTriangle = 0;

    /// Of the vertices that are not its corners.
    std::uint16_t mFirstVertex = 0;
    std::uint8_t mTriangles = 0;
};

struct GraphTriangle {
    /// Up to the polygon's count of them its corners, and from there its detail vertices.
    std::array<std::uint8_t, 3> mCorners{};
    std::uint8_t mEdges = 0;

    /// Whether the edge from `corner` to the next is the polygon's.
    bool isOutline(const std::size_t corner) const { return ((mEdges >> (2 * corner)) & 1) != 0; }
};

/// The tree of a tile's polygons, depth first.
struct GraphTreeNode {
    /// The box round what is under it, in cells from the tile's corner whatever the axis.
    std::array<std::int32_t, 3> mMin{};
    std::array<std::int32_t, 3> mMax{};

    /// A leaf's polygon. Below nought, how many nodes to go back past the last under it.
    std::int32_t mPolygon = 0;
};

/// The corners of a polygon.
struct GraphOutline {
    std::array<glm::vec3, GraphPolygon::sCornersMost> mPlaces;
    std::size_t mCount = 0;

    std::span<const glm::vec3> get() const { return std::span(mPlaces).first(mCount); }
};

/// A place on a polygon.
struct PlaceOnPolygon {
    glm::vec3 mPlace;

    /// Whether what it is nearest to is over the polygon, or under it.
    bool mIsOver = false;
};

/// The polygon of a tile that is nearest to a place.
struct NearestPolygon {
    std::uint32_t mPolygon = 0;
    glm::vec3 mPlace;
    float mDistanceSquared = 0;
};

/// One tile: its polygons and its tree in one block it owns, and their links. Moved and never copied.
///
/// The links and where a connection's ends stand are the `TileGraph`'s to make, once the tile is in it.
class GraphTile {
public:
    explicit GraphTile(const GraphTileSource& source);

    const osg::Vec2i& getPlace() const { return mPlace; }

    const glm::vec3& getMin() const { return mMin; }

    const glm::vec3& getMax() const { return mMax; }

    float getClimb() const { return mClimb; }

    float getLinkReach() const { return mLinkReach; }

    /// The ground's, and after them one for each of `getConnections`.
    std::span<const GraphPolygon> getPolygons() const { return mPolygons; }

    std::span<const glm::vec3> getVertices() const { return mVertices; }

    std::span<const GraphConnection> getConnections() const { return mConnections; }

    std::span<const GraphTriangle> getTriangles(std::uint32_t polygon) const;

    const GraphLink& getLink(const std::uint32_t link) const { return mLinks[link]; }

    /// A corner of a polygon.
    const glm::vec3& getCorner(const GraphPolygon& polygon, const std::size_t corner) const {
        return mVertices[polygon.mVertices[corner]];
    }

    /// A corner of a triangle of `polygon`'s.
    const glm::vec3& getCorner(std::uint32_t polygon, const GraphTriangle& triangle, std::size_t corner) const;

    GraphOutline getOutline(const GraphPolygon& polygon) const;

    PlaceOnPolygon getNearestOn(std::uint32_t polygon, const glm::vec3& place) const;

    /// The nearest of the ground's polygons that `include` opens and whose boxes come within `reach` of `place`. None
    /// where the square of its distance is not under `distanceSquaredMost`. One that `place` is over or under is as
    /// near as the step to it is higher than a walker's.
    std::optional<NearestPolygon> findNearest(
        const glm::vec3& place,
        const glm::vec3& reach,
        Flags include,
        float distanceSquaredMost
    ) const;

    /// The nearest place to `place` of each of the ground's polygons whose box comes within `reach` of it, in `found`.
    void findWithin(const glm::vec3& place, const glm::vec3& reach, std::vector<NearestPolygon>& found) const;

    /// Gives the tile the ground it has for the ends round it, in the order of their keys, each key once.
    void setLandings(std::vector<GraphLanding> landings);

    /// The ground the tile has for the `end` of a connection of `area` to or from `other`, or null.
    const GraphLanding* findLanding(const glm::vec3& end, const glm::vec3& other, AreaType area) const;

    /// Makes `link` the first of `polygon`'s.
    void addLink(std::uint32_t polygon, const GraphLink& link);

    /// Takes away every link to a polygon from `first` to `last`.
    void removeLinks(PolygonRef first, PolygonRef last);

    /// Takes away those of one `polygon`.
    void removeLinks(std::uint32_t polygon, PolygonRef first, PolygonRef last);

    /// Puts a corner of a connection's polygon where it meets the ground.
    void setCorner(const GraphPolygon& connection, const std::size_t corner, const glm::vec3& place) {
        mVertices[connection.mVertices[corner]] = place;
    }

private:
    osg::Vec2i mPlace;
    glm::vec3 mMin;
    glm::vec3 mMax;
    float mCellsPerUnit;
    float mClimb;
    float mLinkReach;

    std::unique_ptr<std::byte[]> mBlock;
    std::span<glm::vec3> mVertices;
    std::span<GraphPolygon> mPolygons;
    std::span<GraphDetail> mDetails;
    std::span<glm::vec3> mDetailVertices;
    std::span<GraphTriangle> mTriangles;
    std::span<GraphTreeNode> mTree;
    std::span<GraphConnection> mConnections;
    std::vector<GraphLanding> mLandings;

    /// How many a tile gets is its neighbours' to say. Those that went make a list from `mFreeLink`.
    std::vector<GraphLink> mLinks;
    std::uint32_t mFreeLink = sNoLink;

    /// How many links a tile has for the most part.
    static std::size_t guessLinks(const GraphTileSource& source);

    void copyPolygons(const GraphTileSource& source);
    void copyDetails(const GraphTileSource& source);

    std::optional<float> getHeightOn(std::uint32_t polygon, const glm::vec3& place) const;

    NearestPolygon measure(std::uint32_t polygon, const glm::vec3& place) const;

    enum class Edges : std::uint8_t { All, Outline };

    /// The nearest place on those `edges` of a polygon's triangles.
    glm::vec3 getNearestOnEdges(std::uint32_t polygon, const glm::vec3& place, Edges edges) const;
};
} // namespace Nav
