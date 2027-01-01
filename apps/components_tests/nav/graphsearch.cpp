#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <span>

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
#include <components/nav/types/flags.hpp>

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

/// A span with room for less than there is gets the first of it, and an empty one nothing.
TEST_F(NavGraphSearchTest, anAnswerLongerThanItsRoomIsCutAtItsEnd) {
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

    std::array<PolygonRef, 16> whole{};
    const auto path = search.findPath(from, to, mWalk, whole);
    ASSERT_GE(path.size(), 3u) << "one a tile at the least";
    EXPECT_EQ(path.front(), from.mPolygon);
    EXPECT_EQ(path.back(), to.mPolygon);
    std::array<PolygonRef, 2> two{};
    const auto cut = search.findPath(from, to, mWalk, two);
    ASSERT_EQ(cut.size(), 2u);
    EXPECT_EQ(cut[0], path[0]);
    EXPECT_EQ(cut[1], path[1]);
    EXPECT_TRUE(search.findPath(from, to, mWalk, {}).empty());

    // Over a bare floor the way is straight, and its corners are its ends.
    std::array<glm::vec3, 4> corners{};
    ASSERT_EQ(search.findCorners(from.mPlace, to.mPlace, path, corners), 2u);
    EXPECT_EQ(corners[0], from.mPlace);
    EXPECT_EQ(corners[1], to.mPlace);
    EXPECT_EQ(search.findCorners(from.mPlace, to.mPlace, path, std::span(corners).first(1)), 1u);
    EXPECT_EQ(search.findCorners(from.mPlace, to.mPlace, path, {}), 0u);

    // A line goes over as many polygons as a search looks at, each tile one here.
    for (std::int32_t tiles = 1; tiles <= 3; ++tiles) {
        const GraphSearch few(queries->getGraph(), static_cast<std::size_t>(tiles));
        const glm::vec3 hit = few.raycast(from, to.mPlace, mWalk).value();
        const float end = tiles == 3 ? to.mPlace.x : toMesh(at(static_cast<float>(tiles * 128), 0)).x;
        EXPECT_NEAR(hit.x, end, 1e-3f) << tiles;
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
