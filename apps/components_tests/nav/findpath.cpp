#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <span>
#include <stdexcept>
#include <vector>

#include <gtest/gtest.h>

#include <osg/Vec2f>
#include <osg/Vec3f>
#include <osg/io_utils> // IWYU pragma: keep: the vectors' operator<<, which a test's message calls

#include <components/nav/mesh/pathrequest.hpp>
#include <components/nav/types/areatype.hpp>
#include <components/nav/types/flags.hpp>
#include <components/nav/types/link.hpp>
#include <components/nav/types/reach.hpp>
#include <components/nav/types/status.hpp>
#include <components/testing/allocations.hpp>

#include "smallmesh.hpp"
#include "voxelscene.hpp"

namespace Nav {
namespace {
using Tests::at;

/// Two floors 20 apart, that a link of the pathgrid alone joins: each full of pillars, so a way over it is a search.
struct NavFindPathTest : testing::Test, Tests::SmallMesh {
    std::vector<osg::Vec3f> mPath;

    NavFindPathTest() {
        Tests::VoxelScene scene;
        scene.addFloor({ -16, 54 }, { -16, 144 }, 0);
        scene.addFloor({ 74, 144 }, { -16, 144 }, 0);
        for (std::int32_t y = 32; y < 128; y += 32) {
            scene.addWall({ 28, 32 }, { y, y + 4 }, { 0, 60 });
            scene.addWall({ 100, 104 }, { y, y + 4 }, { 0, 60 });
        }
        const Link link{ .mStart = at(40, 64), .mEnd = at(88, 64), .mArea = AreaType_pathgrid };
        put({ 0, 0 }, scene, std::span(&link, 1));
    }

    FoundPath find(const PathRequest& request) { return mMesh.query()->findPath(at(4, 4, 10), request, mPath); }

    /// How many polygons the last search of each kind looked at.
    std::size_t countWhole() const { return mMesh.query()->countNodes(Reach::Goal); }

    std::size_t countNearest() const { return mMesh.query()->countNodes(Reach::Nearest); }
};

TEST_F(NavFindPathTest, aGoalOutOfReachIsKnownWithoutASearch) {
    const osg::Vec3f checkpoint = at(40, 100);
    const PathRequest over{
        .mStart = at(12, 12), .mEnd = at(116, 116), .mInclude = Flag_walk, .mCheckpoints = std::span(&checkpoint, 1)
    };
    EXPECT_EQ(find(over).mStatus, Status::PartialPath);
    EXPECT_EQ(mPath, std::vector<osg::Vec3f>());
    EXPECT_EQ(countWhole(), 0u);
    EXPECT_EQ(countNearest(), 0u);

    PathRequest linked = over;
    linked.mInclude |= Flag_usePathgrid;
    const FoundPath found = find(linked);
    EXPECT_EQ(found.mStatus, Status::Success);
    EXPECT_TRUE(found.mOverPathgrid);
    EXPECT_GT(countWhole(), 0u);
    EXPECT_EQ(countNearest(), 0u) << "that one is for a goal out of reach";
}

/// Two links lead to the goal's floor. The first looked at, straight towards the goal, ends far past it, and the other
/// a few steps from it: each way is priced to where it comes out.
TEST(NavFindPathLinksTest, aWayIsPricedToWhereItEntersAndNotToWhereAnotherDid) {
    Tests::VoxelScene scene;
    scene.addFloor({ -16, 54 }, { -16, 144 }, 0);
    scene.addFloor({ 74, 144 }, { -16, 144 }, 0);
    const Link links[] = { { .mStart = at(40, 64), .mEnd = at(120, 116), .mArea = AreaType_pathgrid },
        { .mStart = at(40, 90), .mEnd = at(90, 66), .mArea = AreaType_pathgrid } };
    Tests::SmallMesh mesh;
    mesh.put({ 0, 0 }, scene, links);
    std::vector<osg::Vec3f> path;
    const PathRequest request{ .mStart = at(20, 64), .mEnd = at(100, 64), .mInclude = Flag_walk | Flag_usePathgrid };
    ASSERT_EQ(mesh.mMesh.query()->findPath(at(4, 4, 10), request, path).mStatus, Status::Success);
    // 33 + 55 + 10 voxels over the second, and 20 + 95 + 56 over the first.
    const std::vector<osg::Vec3f> way{ at(20, 64), at(40, 90), at(90, 66), at(100, 64) };
    ASSERT_EQ(path.size(), way.size());
    for (std::size_t i = 0; i < way.size(); ++i) {
        EXPECT_LT((osg::Vec2f(path[i].x(), path[i].y()) - osg::Vec2f(way[i].x(), way[i].y())).length(), 0.1f) << i;
    }
}

/// Six strips of floor, each too far from the next for a walker, lie against one edge of the next tile's floor.
TEST(NavFindPathBorderTest, anEdgeOnABorderLeadsToEveryPolygonPastIt) {
    Tests::VoxelScene floor;
    floor.addFloor({ -16, 144 }, { -16, 144 }, 0);
    Tests::VoxelScene strips;
    const auto getMiddle = [](const std::int32_t strip) { return 11 + 21 * strip; };
    for (std::int32_t i = 0; i < 6; ++i) {
        strips.addFloor({ -16, 144 }, { getMiddle(i) - 10, getMiddle(i) + 10 }, 0);
    }
    Tests::SmallMesh mesh;
    mesh.put({ 0, 0 }, floor);
    mesh.put({ 1, 0 }, strips);
    for (std::int32_t i = 0; i < 6; ++i) {
        const auto middle = static_cast<float>(getMiddle(i));
        for (const bool isBack : { false, true }) {
            const osg::Vec3f here = at(64, 64);
            const osg::Vec3f there = at(200, middle);
            const PathRequest request{
                .mStart = isBack ? there : here, .mEnd = isBack ? here : there, .mInclude = Flag_walk
            };
            std::vector<osg::Vec3f> path;
            EXPECT_EQ(mesh.mMesh.query()->findPath(at(4, 4, 10), request, path).mStatus, Status::Success)
                << i << ' ' << isBack;
        }
    }
}

/// As near as the ground gets to a goal on the other floor, by the search that is kept for it.
TEST_F(NavFindPathTest, theNearestPlaceToAGoalOutOfReachIsFound) {
    const PathRequest request{
        .mStart = at(12, 12), .mEnd = at(116, 64), .mReach = Reach::Nearest, .mInclude = Flag_walk
    };
    EXPECT_EQ(find(request).mStatus, Status::PartialPath);
    EXPECT_EQ(countWhole(), 0u);
    EXPECT_GT(countNearest(), 0u);
    ASSERT_GE(mPath.size(), 2u);
    // The floor ends at column 54, and a person keeps 7 off its edge.
    EXPECT_NEAR(mPath.back().x(), 47 * Tests::sVoxel, 1.5f * Tests::sVoxel) << mPath.back();
    // The search tells how near a polygon is by the middle of its edge, so the end is a few voxels along from the
    // nearest.
    EXPECT_NEAR(mPath.back().y(), 64 * Tests::sVoxel, 4 * Tests::sVoxel) << mPath.back();
}

/// **An area costs nothing at the least, and never what is no number**: the search for a goal out of reach went round
/// for ever over a cost below nought.
TEST_F(NavFindPathTest, anAreaCostsWhatASearchCanEndWith) {
    constexpr float most = std::numeric_limits<float>::max();
    constexpr float infinity = std::numeric_limits<float>::infinity();
    for (const float refused : { -std::numeric_limits<float>::denorm_min(), -1.0f, infinity, -infinity,
             std::numeric_limits<float>::quiet_NaN() }) {
        EXPECT_THROW(AreaCost{ refused }, std::invalid_argument) << refused;
    }
    for (const float cost : { 0.0f, 1.0f, most }) {
        SCOPED_TRACE(cost);
        EXPECT_EQ(AreaCost(cost), cost);
        PathRequest request{
            .mStart = at(12, 12), .mEnd = at(40, 116), .mReach = Reach::Nearest, .mInclude = Flag_walk
        };
        request.mCosts.mGround = cost;
        EXPECT_EQ(find(request).mStatus, Status::Success);
        request.mEnd = at(116, 116);
        EXPECT_EQ(find(request).mStatus, Status::PartialPath);
    }
}

/// The way is the one without it.
TEST_F(NavFindPathTest, aCheckpointOutOfReachIsPassedOver) {
    const osg::Vec3f other = at(116, 64);
    EXPECT_EQ(
        find({ .mStart = at(12, 12), .mEnd = at(12, 12), .mInclude = Flag_walk, .mCheckpoints = { &other, 1 } })
            .mStatus,
        Status::Success
    );
    EXPECT_EQ(countWhole(), 0u) << "from a polygon to itself is no search, and neither is the checkpoint";

    PathRequest request{ .mStart = at(12, 12), .mEnd = at(12, 116), .mInclude = Flag_walk };
    ASSERT_EQ(find(request).mStatus, Status::Success);
    const std::vector<osg::Vec3f> straight = mPath;

    request.mCheckpoints = std::span(&other, 1);
    EXPECT_EQ(find(request).mStatus, Status::Success);
    EXPECT_EQ(mPath, straight);

    const osg::Vec3f same = at(40, 64);
    request.mCheckpoints = std::span(&same, 1);
    EXPECT_EQ(find(request).mStatus, Status::Success);
    EXPECT_NE(mPath, straight);
    EXPECT_EQ(
        std::ranges::count_if(mPath, [&](const osg::Vec3f& point) { return (point - same).length() < Tests::sVoxel; }),
        1
    ) << "the end of one leg is the start of the next";
}

/// **An open line is open however many polygons it goes over**: past 16 of them it read as blocked. Five tiles, each
/// with a row of pillars either side of the line, whose corners cut the ground between them.
TEST(NavRaycastTest, anOpenLineOverManyPolygonsIsOpen) {
    Tests::SmallMesh mesh;
    Tests::VoxelScene scene;
    scene.addFloor({ -16, 144 }, { -16, 144 }, 0);
    for (std::int32_t x = 0; x < 128; x += 32) {
        for (const std::int32_t y : { 32, 88 }) {
            scene.addWall({ x + 12, x + 20 }, { y + (x % 64) / 8, y + 8 + (x % 64) / 8 }, { 0, 60 });
        }
    }
    for (std::int32_t x = -2; x <= 2; ++x) {
        mesh.put({ x, 0 }, scene);
    }
    const osg::Vec3f start = at(-250, 64);
    const osg::Vec3f end = at(378, 64);
    const std::optional<osg::Vec3f> hit = mesh.mMesh.query()->raycast(at(4, 4, 10), start, end, Flag_walk);
    ASSERT_TRUE(hit.has_value());
    EXPECT_LT((*hit - end).length(), Tests::sVoxel) << *hit;
}

/// A tile put between two questions has the islands numbered again, in memory they have.
TEST_F(NavFindPathTest, aPathAskedForAgainAllocatesNothing) {
    const osg::Vec3f checkpoint = at(40, 100);
    const PathRequest requests[] = {
        { .mStart = at(12, 12), .mEnd = at(116, 116), .mInclude = Flag_walk },
        { .mStart = at(12, 12), .mEnd = at(116, 116), .mReach = Reach::Nearest, .mInclude = Flag_walk },
        { .mStart = at(12, 12),
            .mEnd = at(116, 116),
            .mInclude = Flag_walk | Flag_usePathgrid,
            .mCheckpoints = std::span(&checkpoint, 1) },
    };
    Tests::VoxelScene floor;
    floor.addFloor({ -16, 144 }, { -16, 144 }, 0);
    for (std::int32_t round = 0; round < 2; ++round) {
        put({ 1, 0 }, floor);
        for (const PathRequest& request : requests) {
            const std::size_t allocations = TestingOpenMW::allocationsIn([&] { find(request); });
            if (round > 0) {
                EXPECT_EQ(allocations, 0u);
            }
        }
    }
}
} // namespace
} // namespace Nav
