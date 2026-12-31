#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <numeric>
#include <random>
#include <span>
#include <vector>

#include <gtest/gtest.h>

#include <DetourNavMesh.h>
#include <osg/Vec3f>

#include <components/nav/mesh/navmesh.hpp>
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
        const dtPolyRef from = getPolygon(one);
        const dtPolyRef to = getPolygon(other);
        const auto queries = mMesh.query();
        const dtNavMesh& mesh = *queries->mWhole.getAttachedNavMesh();
        const bool joined = queries->mIslands.areJoined(mesh, from, to, include);
        EXPECT_EQ(queries->mIslands.areJoined(mesh, to, from, include), joined) << "one way and not the other";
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
    put({ 1, 0 }, east);
    EXPECT_TRUE(isJoined());
    mMesh.putEmpty({ 1, 0 });
    put({ 1, 0 }, east);
    EXPECT_TRUE(isJoined()) << "the tile it leads to came again";
    put({ 0, 0 }, west);
    EXPECT_FALSE(isJoined()) << "its own tile came without it";
    put({ 0, 0 }, west, link);
    EXPECT_TRUE(isJoined());
}

/// What `Islands` answers, worked out over the whole mesh at once: a number for each polygon, by its tile's place and
/// its own.
class Flood {
public:
    Flood(const dtNavMesh& mesh, const Flags include)
        : mMesh(mesh) {
        std::uint32_t count = 0;
        for (std::int32_t i = 0; i < mesh.getMaxTiles(); ++i) {
            mFirst.push_back(count);
            const dtMeshTile& tile = *mesh.getTile(i);
            count += tile.header == nullptr ? 0 : static_cast<std::uint32_t>(tile.header->polyCount);
        }
        mNumbers.resize(count);
        std::iota(mNumbers.begin(), mNumbers.end(), 0u);
        for (bool changed = true; changed;) {
            changed = false;
            for (std::int32_t i = 0; i < mesh.getMaxTiles(); ++i) {
                const dtMeshTile& tile = *mesh.getTile(i);
                const std::int32_t polygons = tile.header == nullptr ? 0 : tile.header->polyCount;
                for (std::int32_t j = 0; j < polygons; ++j) {
                    changed |= spread(tile, mesh.getPolyRefBase(&tile) | static_cast<dtPolyRef>(j), include);
                }
            }
        }
    }

    std::uint32_t getNumber(const dtPolyRef polygon) const { return mNumbers[indexOf(polygon)]; }

private:
    const dtNavMesh& mMesh;
    std::vector<std::uint32_t> mFirst;
    std::vector<std::uint32_t> mNumbers;

    std::size_t indexOf(const dtPolyRef polygon) const {
        return std::size_t{ mFirst[mMesh.decodePolyIdTile(polygon)] } + mMesh.decodePolyIdPoly(polygon);
    }

    bool spread(const dtMeshTile& tile, const dtPolyRef polygon, const Flags include) {
        bool changed = false;
        const dtPoly& own = tile.polys[mMesh.decodePolyIdPoly(polygon)];
        for (std::uint32_t link = own.firstLink; link != DT_NULL_LINK; link = tile.links[link].next) {
            const dtPolyRef other = tile.links[link].ref;
            Flags flags = Flag_none;
            EXPECT_TRUE(dtStatusSucceed(mMesh.getPolyFlags(other, &flags)));
            std::uint32_t& one = mNumbers[indexOf(polygon)];
            std::uint32_t& two = mNumbers[indexOf(other)];
            if ((own.flags & include) != 0 && (flags & include) != 0 && one != two) {
                one = two = std::min(one, two);
                changed = true;
            }
        }
        return changed;
    }
};

/// **Islands agree with a flood over the polygons after every change**, over tiles put, put again and taken in random
/// order while the player walks: floors at two heights, water, doors and pathgrid links into any tile around.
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

    TilePosition centre(0, 0);
    std::size_t joined = 0;
    std::size_t parted = 0;
    for (std::int32_t step = 0; step < 300; ++step) {
        const TilePosition tile = centre + TilePosition(draw(-2, 2), draw(-2, 2));
        const std::int32_t deed = draw(0, 9);
        if (deed < 7) {
            std::vector<Link> links;
            const auto place = [&](const std::int32_t reach) {
                return at(
                    static_cast<float>(128 * tile.x() + draw(-reach, 127 + reach)),
                    static_cast<float>(128 * tile.y() + draw(-reach, 127 + reach)), static_cast<float>(draw(0, 1) * 60)
                );
            };
            for (std::int32_t i = 0; i < 6; ++i) {
                const AreaType area = draw(0, 1) == 0 ? AreaType_door : AreaType_pathgrid;
                links.push_back({ .mStart = place(0), .mEnd = place(100), .mArea = area });
            }
            put(tile, scenes[static_cast<std::size_t>(draw(0, 11))], links);
        } else if (deed == 7) {
            mMesh.putEmpty(tile);
        } else if (deed == 8) {
            mMesh.removeLeft();
        } else {
            centre = centre + TilePosition(draw(-1, 1), draw(-1, 1));
            moveTo(centre);
        }

        const auto queries = mMesh.query();
        const dtNavMesh& mesh = *queries->mWhole.getAttachedNavMesh();
        const auto include = static_cast<Flags>(draw(1, sAllFlags));
        std::vector<dtPolyRef> open;
        for (std::int32_t i = 0; i < mesh.getMaxTiles(); ++i) {
            const dtMeshTile& one = *mesh.getTile(i);
            const std::int32_t polygons = one.header == nullptr ? 0 : one.header->polyCount;
            for (std::int32_t j = 0; j < polygons; ++j) {
                if ((one.polys[j].flags & include) != 0) {
                    open.push_back(mesh.getPolyRefBase(&one) | static_cast<dtPolyRef>(j));
                }
            }
        }
        const Flood flood(mesh, include);
        for (std::size_t i = 1; i < open.size(); ++i) {
            const dtPolyRef other = open[static_cast<std::size_t>(draw(0, static_cast<std::int32_t>(i)))];
            const bool expected = flood.getNumber(open[i]) == flood.getNumber(other);
            ASSERT_EQ(queries->mIslands.areJoined(mesh, open[i], other, include), expected)
                << "step " << step << ", flags " << include;
            ++(expected ? joined : parted);
        }
    }
    EXPECT_GT(joined, 1000u);
    EXPECT_GT(parted, 1000u);
}
} // namespace
} // namespace Nav
