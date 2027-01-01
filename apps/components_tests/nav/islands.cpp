#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <numeric>
#include <random>
#include <span>
#include <vector>

#include <gtest/gtest.h>

#include <osg/Vec2i>
#include <osg/Vec3f>

#include <components/nav/graph/graphtile.hpp>
#include <components/nav/graph/polygonref.hpp>
#include <components/nav/graph/tilegraph.hpp>
#include <components/nav/mesh/navmesh.hpp>
#include <components/nav/tile/settingsutils.hpp>
#include <components/nav/tile/tileposition.hpp>
#include <components/nav/types/areatype.hpp>
#include <components/nav/types/flags.hpp>
#include <components/nav/types/link.hpp>

#include "smallmesh.hpp"
#include "voxelscene.hpp"

namespace Nav {
namespace {
using Tests::at;

constexpr Flags sAllFlags = Flag_walk | Flag_swim | Flag_openDoor | Flag_usePathgrid;

/// Ways there and back.
std::vector<Link> join(const osg::Vec3f& one, const osg::Vec3f& other, const AreaType area) {
    return { { .mStart = one, .mEnd = other, .mArea = area }, { .mStart = other, .mEnd = one, .mArea = area } };
}

struct NavIslandsTest : testing::Test, Tests::SmallMesh {
    /// Whether the ground at `one` and at `other` is one island.
    bool areJoined(const osg::Vec3f& one, const osg::Vec3f& other, const Flags include) const {
        const PolygonRef from = getPolygon(one);
        const PolygonRef to = getPolygon(other);
        const auto queries = mMesh.query();
        const bool joined = queries->areJoined(from, to, include);
        EXPECT_EQ(queries->areJoined(to, from, include), joined) << "one way and not the other";
        return joined;
    }
};

/// Floors of a tile each, with the tile between them put and taken.
TEST_F(NavIslandsTest, aTileBetweenTwoFloorsJoinsThem) {
    Tests::VoxelScene floor;
    floor.addFloor({ -16, 144 }, { -16, 144 }, 0);
    put({ -1, 0 }, floor);
    put({ 1, 0 }, floor);
    const osg::Vec3f west = at(-64, 64);
    const osg::Vec3f east = at(192, 64);
    EXPECT_TRUE(areJoined(west, at(-20, 20), Flag_walk));
    EXPECT_FALSE(areJoined(west, east, Flag_walk));

    put({ 0, 0 }, floor);
    EXPECT_TRUE(areJoined(west, east, Flag_walk));

    mMesh.putEmpty({ 0, 0 });
    EXPECT_FALSE(areJoined(west, east, Flag_walk));

    // The same tile come again, with a wall across it.
    Tests::VoxelScene parted = floor;
    parted.addWall({ 60, 64 }, { -16, 144 }, { 0, 60 });
    put({ 0, 0 }, parted);
    EXPECT_TRUE(areJoined(west, at(20, 64), Flag_walk));
    EXPECT_TRUE(areJoined(at(110, 64), east, Flag_walk));
    EXPECT_FALSE(areJoined(west, east, Flag_walk));
}

/// Two floors in one tile, a gap of 20 between them, that a link alone joins: for who may use it, there and back, and
/// for a link one way as well.
TEST_F(NavIslandsTest, aLinkJoinsTwoFloorsForWhoMayUseIt) {
    Tests::VoxelScene floors;
    floors.addFloor({ -16, 54 }, { -16, 144 }, 0);
    floors.addFloor({ 74, 144 }, { -16, 144 }, 0);
    const osg::Vec3f here = at(20, 64);
    const osg::Vec3f there = at(100, 64);
    const std::vector<Link> door = join(at(40, 64), at(88, 64), AreaType_door);
    const std::vector<Link> pathgrid = join(at(40, 64), at(88, 64), AreaType_pathgrid);

    const struct {
        const char* mName = "";
        std::span<const Link> mLinks;
        Flags mInclude = Flag_none;
        bool mJoined = false;
    } cases[] = {
        { "nothing between them", {}, sAllFlags, false },
        { "a door", door, Flag_walk | Flag_openDoor, true },
        { "a door, for who opens none", door, Flag_walk | Flag_swim | Flag_usePathgrid, false },
        { "the pathgrid", pathgrid, Flag_walk | Flag_usePathgrid, true },
        { "the pathgrid, not asked for", pathgrid, Flag_walk | Flag_swim | Flag_openDoor, false },
        { "the pathgrid one way", std::span(pathgrid).first(1), Flag_walk | Flag_usePathgrid, true },
        { "nothing again", {}, sAllFlags, false },
    };

    for (const auto& [name, links, include, joined] : cases) {
        put({ 0, 0 }, floors, links);
        EXPECT_EQ(areJoined(here, there, include), joined) << name;
    }
}

/// A link into the tile beside its own goes with either tile, and comes back with it.
TEST_F(NavIslandsTest, aLinkIntoTheNextTileGoesWithEither) {
    Tests::VoxelScene west;
    west.addFloor({ -16, 110 }, { -16, 144 }, 0);
    Tests::VoxelScene east;
    east.addFloor({ 20, 144 }, { -16, 144 }, 0);
    const std::vector<Link> link{ { .mStart = at(96, 64), .mEnd = at(162, 64), .mArea = AreaType_pathgrid } };
    const auto isJoined = [&] { return areJoined(at(30, 64), at(200, 64), Flag_walk | Flag_usePathgrid); };
    put({ 0, 0 }, west, link);
    put({ 1, 0 }, east, link);
    EXPECT_TRUE(isJoined());
    mMesh.putEmpty({ 1, 0 });
    put({ 1, 0 }, east, link);
    EXPECT_TRUE(isJoined()) << "the tile it leads to came again";
    put({ 0, 0 }, west);
    EXPECT_FALSE(isJoined()) << "its own tile came without it";
    put({ 0, 0 }, west, link);
    EXPECT_TRUE(isJoined());
}

/// **A link joins the tiles of its ends however far apart they are**, and goes with either.
TEST_F(NavIslandsTest, aLinkOverSeveralTilesGoesWithEither) {
    Tests::VoxelScene floor;
    floor.addFloor({ -16, 144 }, { -16, 144 }, 0);
    for (const TilePosition& end : { TilePosition(0, 0), TilePosition(1, 1), TilePosition(1, -2) }) {
        SCOPED_TRACE(testing::Message() << end.x() << ", " << end.y());
        const TilePosition start(-1, 0);
        const osg::Vec3f here = at(-64, 64);
        const osg::Vec3f there = at(static_cast<float>(128 * end.x() + 64), static_cast<float>(128 * end.y() + 64));
        const std::vector<Link> link{ { .mStart = here, .mEnd = there, .mArea = AreaType_pathgrid } };
        // The first ends beside its own tile, and the ground alone joins them.
        const bool isBeside = end == TilePosition(0, 0);
        const auto isJoined = [&] { return areJoined(here, there, Flag_walk | Flag_usePathgrid); };
        put(start, floor, link);
        put(end, floor, link);
        EXPECT_TRUE(isJoined());
        mMesh.putEmpty(end);
        put(end, floor, link);
        EXPECT_TRUE(isJoined()) << "the tile it leads to came again";
        put(start, floor);
        EXPECT_EQ(isJoined(), isBeside) << "its own tile came without it";
        mMesh.putEmpty(end);
        put(start, floor, link);
        put(end, floor, link);
        EXPECT_TRUE(isJoined()) << "its own tile came first";
        mMesh.putEmpty(start);
        mMesh.putEmpty(end);
    }
}

/// **A tile's border parts no room**: an end whose own room has its ground in the next tile alone is joined to that,
/// whichever of the two came first, and not to the ground behind the wall in its own.
TEST_F(NavIslandsTest, anEndByABorderJoinsItsOwnRoomInTheNextTile) {
    Tests::VoxelScene west;
    west.addFloor({ -16, 144 }, { -16, 144 }, 0);
    west.addWall({ 121, 122 }, { -16, 144 }, { 0, 60 });
    Tests::VoxelScene east;
    east.addFloor({ -16, 144 }, { -16, 144 }, 0);
    east.addWall({ -7, -6 }, { -16, 144 }, { 0, 60 });
    const osg::Vec3f behind = at(60, 64);
    const osg::Vec3f room = at(200, 64);
    // Two voxels inside the west tile's border, and five past the wall.
    const std::vector<Link> link{ { .mStart = at(126, 64), .mEnd = at(190, 64), .mArea = AreaType_pathgrid } };
    const auto isJoined = [&] { return areJoined(behind, room, Flag_walk | Flag_usePathgrid); };
    for (const bool isWestFirst : { true, false }) {
        SCOPED_TRACE(isWestFirst);
        put(isWestFirst ? TilePosition(0, 0) : TilePosition(1, 0), isWestFirst ? west : east, link);
        put(isWestFirst ? TilePosition(1, 0) : TilePosition(0, 0), isWestFirst ? east : west, link);
        EXPECT_FALSE(isJoined());
        mMesh.putEmpty({ 0, 0 });
        mMesh.putEmpty({ 1, 0 });
    }

    // Two floors in the east tile, and the start in the west one, which has none.
    Tests::VoxelScene floors;
    floors.addFloor({ -16, 50 }, { -16, 144 }, 0);
    floors.addFloor({ 70, 144 }, { -16, 144 }, 0);
    const std::vector<Link> over{ { .mStart = at(126, 64), .mEnd = at(218, 64), .mArea = AreaType_pathgrid } };
    put({ 1, 0 }, floors, over);
    EXPECT_TRUE(areJoined(at(150, 64), at(220, 64), Flag_walk | Flag_usePathgrid));
    EXPECT_FALSE(areJoined(at(150, 64), at(220, 64), Flag_walk));
}

/// What `Islands` answers, worked out over the whole mesh at once: a number for each polygon, by its tile's place and
/// its own.
class Flood {
public:
    Flood(const TileGraph& graph, const Flags include)
        : mGraph(graph) {
        std::uint32_t count = 0;
        for (std::uint32_t i = 0; i < graph.getTilesMost(); ++i) {
            mFirst.push_back(count);
            count += countPolygons(graph, i);
        }
        mNumbers.resize(count);
        std::iota(mNumbers.begin(), mNumbers.end(), 0u);
        for (bool changed = true; changed;) {
            changed = false;
            for (std::uint32_t i = 0; i < graph.getTilesMost(); ++i) {
                for (std::uint32_t j = 0; j < countPolygons(graph, i); ++j) {
                    changed |= spread({ .mTile = i, .mPolygon = j }, include);
                }
            }
        }
    }

    std::uint32_t getNumber(const PolygonRef polygon) const { return mNumbers[indexOf(mGraph.getIndices(polygon))]; }

    static std::uint32_t countPolygons(const TileGraph& graph, const std::uint32_t tile) {
        const GraphTile* const counted = graph.getTile(tile);
        return counted == nullptr ? 0 : static_cast<std::uint32_t>(counted->getPolygons().size());
    }

private:
    const TileGraph& mGraph;
    std::vector<std::uint32_t> mFirst;
    std::vector<std::uint32_t> mNumbers;

    std::size_t indexOf(const PolygonIndices& polygon) const {
        return std::size_t{ mFirst[polygon.mTile] } + polygon.mPolygon;
    }

    bool spread(const PolygonIndices& polygon, const Flags include) {
        bool changed = false;
        const GraphTile& tile = *mGraph.getTile(polygon.mTile);
        const GraphPolygon& own = tile.getPolygons()[polygon.mPolygon];
        for (std::uint32_t link = own.mFirstLink; link != sNoLink; link = tile.getLink(link).mNext) {
            const PolygonIndices other = mGraph.getIndices(tile.getLink(link).mTo);
            const Flags flags = mGraph.getTile(other.mTile)->getPolygons()[other.mPolygon].mFlags;
            std::uint32_t& one = mNumbers[indexOf(polygon)];
            std::uint32_t& two = mNumbers[indexOf(other)];
            if ((own.mFlags & include) != 0 && (flags & include) != 0 && one != two) {
                one = two = std::min(one, two);
                changed = true;
            }
        }
        return changed;
    }
};

/// **Islands agree with a flood over the polygons after every change**, over tiles put, put again and taken in random
/// order while the player walks: floors at two heights, water, doors and pathgrid links into tiles as
/// many as three away.
TEST_F(NavIslandsTest, islandsAgreeWithAFloodWhateverTheOrder) {
    std::mt19937 random(7);
    const auto draw = [&](const std::int32_t from, const std::int32_t to) {
        return std::uniform_int_distribution(from, to)(random);
    };
    std::vector<Tests::VoxelScene> scenes(12);
    for (Tests::VoxelScene& scene : scenes) {
        for (std::int32_t i = 0; i < 4; ++i) {
            const std::int32_t x = draw(0, 3) * 40 - 16;
            const std::int32_t y = draw(0, 3) * 40 - 16;
            const AreaType area = draw(0, 3) == 0 ? AreaType_door : AreaType_ground;
            scene.addFloor({ x, x + draw(1, 3) * 40 }, { y, y + draw(1, 3) * 40 }, draw(0, 1) * 60, area);
        }
        if (draw(0, 2) == 0) {
            scene.addWater(30);
        }
    }

    std::vector<Link> links;
    for (std::int32_t i = 0; i < 2000; ++i) {
        const osg::Vec2i start(draw(-9 * 128, 9 * 128), draw(-9 * 128, 9 * 128));
        const osg::Vec2i end = start + osg::Vec2i(draw(-384, 384), draw(-384, 384));
        const auto place = [&](const osg::Vec2i& on) {
            return at(static_cast<float>(on.x()), static_cast<float>(on.y()), static_cast<float>(draw(0, 1) * 60));
        };
        const AreaType area = draw(0, 1) == 0 ? AreaType_door : AreaType_pathgrid;
        links.push_back({ .mStart = place(start), .mEnd = place(end), .mArea = area });
    }

    TilePosition centre(0, 0);
    std::size_t joined = 0;
    std::size_t parted = 0;
    for (std::int32_t step = 0; step < 300; ++step) {
        const TilePosition tile = centre + TilePosition(draw(-2, 2), draw(-2, 2));
        const std::int32_t deed = draw(0, 9);
        if (deed < 7) {
            std::vector<Link> here;
            std::ranges::copy_if(links, std::back_inserter(here), [&](const Link& link) {
                const auto isHere = [&](const osg::Vec3f& place) {
                    return getTilesAround(mSettings, toNavMeshCoordinates(mSettings, place)).contains(tile);
                };
                return isHere(link.mStart) || isHere(link.mEnd);
            });
            put(tile, scenes[static_cast<std::size_t>(draw(0, 11))], here);
        } else if (deed == 7) {
            mMesh.putEmpty(tile);
        } else if (deed == 8) {
            mMesh.removeLeft();
        } else {
            centre = centre + TilePosition(draw(-1, 1), draw(-1, 1));
            moveTo(centre);
        }

        const auto queries = mMesh.query();
        const TileGraph& graph = queries->getGraph();
        const auto include = static_cast<Flags>(draw(1, sAllFlags));
        std::vector<PolygonRef> open;
        for (std::uint32_t i = 0; i < graph.getTilesMost(); ++i) {
            for (std::uint32_t j = 0; j < Flood::countPolygons(graph, i); ++j) {
                if ((graph.getTile(i)->getPolygons()[j].mFlags & include) != 0) {
                    open.push_back(graph.getRef(i, j));
                }
            }
        }
        const Flood flood(graph, include);
        for (std::size_t i = 1; i < open.size(); ++i) {
            const PolygonRef other = open[static_cast<std::size_t>(draw(0, static_cast<std::int32_t>(i)))];
            const bool expected = flood.getNumber(open[i]) == flood.getNumber(other);
            ASSERT_EQ(queries->areJoined(open[i], other, include), expected)
                << "step " << step << ", flags " << include;
            ++(expected ? joined : parted);
        }
    }
    EXPECT_GT(joined, 1000u);
    EXPECT_GT(parted, 1000u);
}
} // namespace
} // namespace Nav
