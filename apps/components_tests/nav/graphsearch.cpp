#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <span>
#include <vector>

#include <gtest/gtest.h>

#include <glm/vec3.hpp>
#include <osg/Vec2i>
#include <osg/Vec3f>

#include <components/nav/graph/graphsearch.hpp>
#include <components/nav/graph/graphtile.hpp>
#include <components/nav/graph/polygonref.hpp>
#include <components/nav/graph/searchfilter.hpp>
#include <components/nav/graph/searchnodes.hpp>
#include <components/nav/graph/tilegraph.hpp>
#include <components/nav/tile/settingsutils.hpp>
#include <components/nav/types/areatype.hpp>
#include <components/nav/types/flags.hpp>
#include <components/nav/types/voxelcorner.hpp>

#include "smallmesh.hpp"
#include "voxelscene.hpp"

namespace Nav {
namespace {
using Tests::at;

/// A floor of 128 voxels to a side.
struct NavGraphSearchTest : testing::Test, Tests::SmallMesh {
    static constexpr std::size_t sNodesMost = 1024;
    const SearchFilter mWalk{ Flag_walk };

    NavGraphSearchTest() {
        Tests::VoxelScene scene;
        scene.addFloor({ 0, 128 }, { 0, 128 }, 0);
        put({ 0, 0 }, scene);
    }

    glm::vec3 toMesh(const osg::Vec3f& place) const { return toNavMeshCoordinates(mSettings, place); }
};

/// 4 to the polygon and 3 over it.
TEST(NavSearchNodesTest, aPlaceIsReachedStraightOverItsPolygonFromAnyWayInThatIsKnown) {
    constexpr PolygonRef polygon{ 7 };
    const glm::vec3 place(3, 0, 0);
    SearchNodes nodes(8);
    SearchNode& node = *nodes.get(polygon, 1);
    node.mCost = 4;
    EXPECT_FALSE(nodes.isReached(polygon, place, 100, 1)) << "no way to it is known yet";
    nodes.open(node);
    EXPECT_TRUE(nodes.isReached(polygon, place, 7, 1));
    EXPECT_FALSE(nodes.isReached(polygon, place, 6.9f, 1));
    EXPECT_FALSE(nodes.isReached(polygon, place, 7, 2)) << "4 and twice 3";
    EXPECT_TRUE(nodes.isReached(polygon, place, 10, 2));
    EXPECT_FALSE(nodes.isReached(PolygonRef{ 8 }, place, 100, 1));
    EXPECT_EQ(nodes.closeNearest(), &node);
    EXPECT_TRUE(nodes.isReached(polygon, place, 7, 1)) << "a closed one is as near";

    SearchNode& second = *nodes.get(polygon, 2);
    second.mPlace = glm::vec3(2, 0, 0);
    second.mCost = 1;
    nodes.open(second);
    EXPECT_TRUE(nodes.isReached(polygon, place, 2, 1)) << "over either way in";
}

/// What a script hands over reaches a search as it is.
TEST_F(NavGraphSearchTest, aPlaceThatIsNotFiniteIsOnNoPolygon) {
    const glm::vec3 good = toMesh(at(64, 64));
    const glm::vec3 reach(1, 1, 1);
    const auto queries = mMesh.query();
    const GraphSearch search(queries->getGraph(), sNodesMost);
    const std::optional<GraphPlace> from = search.findNearest(good, reach, mWalk);
    ASSERT_TRUE(from.has_value());
    EXPECT_TRUE(search.raycast(*from, toMesh(at(80, 80)), mWalk).has_value());

    for (const float wrong : { std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity() }) {
        for (std::int32_t axis = 0; axis < 3; ++axis) {
            glm::vec3 place = good;
            place[axis] = wrong;
            glm::vec3 far = reach;
            far[axis] = wrong;
            EXPECT_FALSE(search.findNearest(place, reach, mWalk).has_value()) << wrong << ' ' << axis;
            EXPECT_FALSE(search.findNearest(good, far, mWalk).has_value()) << wrong << ' ' << axis;
            EXPECT_FALSE(search.raycast(*from, place, mWalk).has_value()) << wrong << ' ' << axis;
        }
    }
}

/// Whatever the vector it goes into held before.
TEST_F(NavGraphSearchTest, anAnswerIsWholeHoweverLongItIs) {
    const glm::vec3 reach(1, 1, 1);
    Tests::VoxelScene floor;
    floor.addFloor({ -16, 144 }, { -16, 144 }, 0);
    for (std::int32_t x = 0; x < 3; ++x) {
        put({ x, 0 }, floor);
    }
    const auto queries = mMesh.query();
    GraphSearch search(queries->getGraph(), sNodesMost);
    const GraphPlace from = search.findNearest(toMesh(at(20, 64)), reach, mWalk).value();
    const GraphPlace to = search.findNearest(toMesh(at(2 * 128 + 100, 64)), reach, mWalk).value();

    std::vector<PolygonRef> path;
    search.findPath(from, to, mWalk, path);
    ASSERT_GE(path.size(), 3u) << "one a tile at the least";
    EXPECT_EQ(path.front(), from.mPolygon);
    EXPECT_EQ(path.back(), to.mPolygon);
    std::vector<PolygonRef> again(100, PolygonRef{ 1 });
    search.findPath(from, to, mWalk, again);
    EXPECT_EQ(again, path);
    search.findPath(from, from, mWalk, again);
    EXPECT_EQ(again, std::vector<PolygonRef>{ from.mPolygon });

    // Over a bare floor the way is straight, and its corners are its ends.
    std::vector<glm::vec3> corners(5);
    search.findCorners(from.mPlace, to.mPlace, path, corners);
    EXPECT_EQ(corners, (std::vector<glm::vec3>{ from.mPlace, to.mPlace }));

    // A line goes over as many polygons as a search looks at, each tile one here.
    for (std::int32_t tiles = 1; tiles <= 3; ++tiles) {
        const GraphSearch few(queries->getGraph(), static_cast<std::size_t>(tiles));
        const glm::vec3 hit = few.raycast(from, to.mPlace, mWalk).value();
        const float end = tiles == 3 ? to.mPlace.x : toMesh(at(static_cast<float>(tiles * 128), 0)).x;
        EXPECT_NEAR(hit.x, end, 1e-3f) << tiles;
    }
}

/// A square on each side of the border between two tiles, 20 voxels along it. The second has a corner 8 along it, and
/// so two edges there: a line and a way go over either.
TEST(NavGraphBorderTest, aPolygonIsComeToOverEachOfItsEdgesOnTheBorder) {
    constexpr std::uint16_t none = 0xffff;
    constexpr float voxel = 0.2f;
    constexpr float side = 128 * voxel;
    const std::array<std::uint8_t, 1> areas{ AreaType_ground };
    const auto makeTile
        = [&](const std::int32_t place, const auto& corners, const auto& polygon, const auto& triangles) {
              const std::array<std::array<std::uint8_t, 2>, 1> details{
                  { { 0, static_cast<std::uint8_t>(triangles.size() / 4) } }
              };
              return GraphTile(
                  GraphTileSource{ .mPlace = { place, 0 },
                      .mMin = glm::vec3(static_cast<float>(place) * side, 0, 0),
                      .mMax = glm::vec3(static_cast<float>(place + 1) * side, 1, side),
                      .mCellSize = voxel,
                      .mCellHeight = voxel,
                      .mClimb = 1,
                      .mVertices = corners,
                      .mPolygons = polygon,
                      .mAreas = areas,
                      .mDetails = details,
                      .mDetailVertices = {},
                      .mDetailTriangles = triangles,
                      .mConnections = {} }
              );
          };
    TileGraph graph({ .mTileSide = side, .mTilesMost = 2, .mPolygonsMost = 4 });
    graph.add(makeTile(
        0,
        std::array<VoxelCorner, 4>{ { { .mColumn = 108 }, { .mColumn = 108, .mRow = 20 },
            { .mColumn = 128, .mRow = 20 }, { .mColumn = 128 } } },
        std::array<std::uint16_t, 12>{ 0, 1, 2, 3, none, none, none, none, 0x8002, none, none, none },
        std::array<std::uint8_t, 8>{ 0, 1, 2, 0, 0, 2, 3, 0 }
    ));
    graph.add(makeTile(
        1,
        std::array<VoxelCorner, 5>{ { { .mColumn = 0 }, { .mColumn = 0, .mRow = 8 }, { .mColumn = 0, .mRow = 20 },
            { .mColumn = 20, .mRow = 20 }, { .mColumn = 20 } } },
        std::array<std::uint16_t, 12>{ 0, 1, 2, 3, 4, none, 0x8000, 0x8000, none, none, none, none },
        std::array<std::uint8_t, 12>{ 1, 2, 3, 0, 1, 3, 4, 0, 1, 4, 0, 0 }
    ));
    GraphSearch search(graph, 8);
    const SearchFilter walk(Flag_walk);

    for (const float row : { 4.0f, 14.0f }) {
        for (const bool isBack : { false, true }) {
            SCOPED_TRACE(testing::Message() << row << ' ' << isBack);
            const std::optional<GraphPlace> from
                = search.findNearest(glm::vec3(isBack ? 138 : 118, 0, row) * voxel, glm::vec3(0.1f, 1, 0.1f), walk);
            const std::optional<GraphPlace> to
                = search.findNearest(glm::vec3(isBack ? 118 : 138, 0, row) * voxel, glm::vec3(0.1f, 1, 0.1f), walk);
            ASSERT_TRUE(from.has_value());
            ASSERT_TRUE(to.has_value());

            const std::optional<glm::vec3> reached = search.raycast(*from, to->mPlace, walk);
            ASSERT_TRUE(reached.has_value());
            EXPECT_NEAR(reached->x, to->mPlace.x, 1e-3f);

            std::vector<PolygonRef> path;
            search.findPath(*from, *to, walk, path);
            EXPECT_EQ(path, (std::vector<PolygonRef>{ from->mPolygon, to->mPolygon }));
            std::vector<glm::vec3> corners;
            search.findCorners(from->mPlace, to->mPlace, path, corners);
            EXPECT_EQ(corners, (std::vector<glm::vec3>{ from->mPlace, to->mPlace })) << "the straight way";
        }
    }
}

/// The ground is the far quarter of the tile, and the tile's own least corner is 64 voxels from it each way.
TEST_F(NavGraphSearchTest, theCornerOfATileIsNoPolygons) {
    Tests::VoxelScene scene;
    scene.addFloor({ 64, 128 }, { 64, 128 }, 0);
    put({ 0, 0 }, scene);
    const auto queries = mMesh.query();
    const GraphSearch search(queries->getGraph(), sNodesMost);
    const glm::vec3 reach(1, 1, 1);
    EXPECT_TRUE(search.findNearest(toMesh(at(96, 96)), reach, mWalk).has_value());
    const glm::vec3 corner = queries->getGraph().getTile(queries->getGraph().findAt({ 0, 0 }).value())->getMin();
    EXPECT_FALSE(search.findNearest(corner, reach, mWalk).has_value());
}

/// A script says how far off a goal may be, and may say anything.
TEST_F(NavGraphSearchTest, aReachPastAllTheGroundLooksAtTheTilesThereAre) {
    Tests::VoxelScene floor;
    floor.addFloor({ 0, 128 }, { 0, 128 }, 0);
    put({ -2, 1 }, floor);
    const auto queries = mMesh.query();
    const GraphSearch search(queries->getGraph(), sNodesMost);
    const auto isOn = [&](const glm::vec3& place, const float reach, const osg::Vec2i& tile) {
        const auto found = search.findNearest(place, glm::vec3(reach, reach, reach), mWalk);
        return found.has_value()
            && queries->getGraph().getIndices(found->mPolygon).mTile == queries->getGraph().findAt(tile).value();
    };
    for (const float reach : { 1e6f, 1e18f, std::numeric_limits<float>::max() }) {
        EXPECT_TRUE(isOn(glm::vec3(1000, 0, 0), reach, { 0, 0 })) << reach;
        EXPECT_TRUE(isOn(glm::vec3(-1000, 0, 0), reach, { -2, 1 })) << reach;
    }
    EXPECT_FALSE(isOn(glm::vec3(1e30f, 0, 0), 1, { 0, 0 }));
    EXPECT_FALSE(isOn(glm::vec3(0, 0, -1e30f), 1, { 0, 0 }));
}

/// A radius of nothing is a circle too.
TEST_F(NavGraphSearchTest, aRandomPlaceIsAskedOfACircle) {
    const auto queries = mMesh.query();
    GraphSearch search(queries->getGraph(), sNodesMost);
    const GraphPlace around = search.findNearest(toMesh(at(64, 64)), glm::vec3(1, 1, 1), mWalk).value();
    float (*const half)() = [] { return 0.5f; };
    EXPECT_TRUE(search.findRandomNear(around, 0, mWalk, half).has_value());
    EXPECT_FALSE(search.findRandomNear(around, -1, mWalk, half).has_value());
    EXPECT_FALSE(search.findRandomNear(around, std::numeric_limits<float>::quiet_NaN(), mWalk, half).has_value());
    EXPECT_FALSE(search.findRandomNear(around, std::numeric_limits<float>::infinity(), mWalk, half).has_value());
}
} // namespace
} // namespace Nav
