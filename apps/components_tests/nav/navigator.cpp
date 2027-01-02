#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <future>
#include <memory>
#include <optional>
#include <span>
#include <string_view>
#include <thread>
#include <vector>

#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <BulletCollision/CollisionShapes/btBoxShape.h>
#include <BulletCollision/CollisionShapes/btBvhTriangleMeshShape.h>
#include <BulletCollision/CollisionShapes/btCompoundShape.h>
#include <BulletCollision/CollisionShapes/btScaledBvhTriangleMeshShape.h>
#include <BulletCollision/CollisionShapes/btTriangleMesh.h>
#include <osg/io_utils> // IWYU pragma: keep: the vectors' operator<<, which a test's message calls

#include <components/disk/filesystem.hpp>
#include <components/esm3/loadland.hpp>
#include <components/nav/mesh/navmesh.hpp>
#include <components/nav/navigator/navigator.hpp>
#include <components/nav/navigator/queries.hpp>
#include <components/nav/store/tilestore.hpp>
#include <components/nav/tile/settingsutils.hpp>
#include <components/resource/cachebudget.hpp>
#include <components/testing/death.hpp>
#include <components/testing/util.hpp>
#include <components/threads/threadsystem.hpp>
#include <components/vitals/block.hpp>
#include <components/vitals/board.hpp>

#include "operators.hpp" // IWYU pragma: keep: the operators a test's matchers and messages call
#include "settings.hpp"

namespace {
MATCHER_P3(Vec3fEq, x, y, z, "") {
    return std::abs(static_cast<double>(arg.x()) - static_cast<double>(x)) < 1e-3
        && std::abs(static_cast<double>(arg.y()) - static_cast<double>(y)) < 1e-3
        && std::abs(static_cast<double>(arg.z()) - static_cast<double>(z)) < 1e-3;
}

MATCHER_P4(Vec3fEq, x, y, z, precision, "") {
    return std::abs(static_cast<double>(arg.x()) - static_cast<double>(x)) < static_cast<double>(precision)
        && std::abs(static_cast<double>(arg.y()) - static_cast<double>(y)) < static_cast<double>(precision)
        && std::abs(static_cast<double>(arg.z()) - static_cast<double>(z)) < static_cast<double>(precision);
}

using namespace testing;
using namespace Nav;
using namespace Nav::Tests;

constexpr std::int32_t heightfieldTileSize = ESM::Land::REAL_SIZE / (ESM::Land::LAND_SIZE - 1);

struct DetourNavigatorNavigatorTest : Test {
    Settings mSettings = makeSettings();
    Resource::CacheBudget mBudget{ Resource::CacheBudget::sUnbounded };
    Threads::ThreadSystem mThreads{ 2 };
    Disk::FileSystem mDisk;
    TileStore mStore{ mThreads, mDisk, TestingOpenMW::currentTestDirPath() / "navmesh" };
    std::unique_ptr<Vitals::Board> mBoard = std::make_unique<Vitals::Board>(std::span<std::byte>());
    std::unique_ptr<Navigator> mNavigator = std::make_unique<Navigator>(mThreads, *mBoard, mSettings, &mStore, mBudget);

    /// One with the settings as they are now, and a board of its own.
    void makeNavigator(TileStore* const store) {
        mNavigator.reset();
        mBoard = std::make_unique<Vitals::Board>(std::span<std::byte>());
        mNavigator = std::make_unique<Navigator>(mThreads, *mBoard, mSettings, store, mBudget);
    }

    const osg::Vec3f mPlayerPosition{ 256, 256, 0 };
    const ESM::RefId mWorldspace = ESM::RefId::stringRefId("sys::default");
    const ObjectId mWalker{ std::size_t{ 1 } };
    const AgentBounds mAgentBounds{ .mShapeType = CollisionShapeType::Aabb, .mHalfExtents = { 29, 29, 66 } };
    osg::Vec3f mStart{ 52, 460, 1 };
    osg::Vec3f mEnd{ 460, 52, 1 };
    std::vector<osg::Vec3f> mPath;
    const osg::Vec2i mCellPosition{ 0, 0 };
    const btTransform mTransform{ btMatrix3x3::getIdentity(), btVector3(256, 256, 0) };

    /// Looks for a way for `mAgentBounds`, which goes into `mPath`.
    FoundPath find(
        const osg::Vec3f& start,
        const osg::Vec3f& end,
        const Flags flags,
        const float endTolerance = 0.0f,
        const std::span<const osg::Vec3f> checkpoints = {},
        const Reach reach = Reach::Goal
    ) {
        const PathRequest request{ .mStart = start,
            .mEnd = end,
            .mReach = reach,
            .mInclude = flags,
            .mEndTolerance = endTolerance,
            .mCheckpoints = checkpoints };
        return findPath(*mNavigator, mAgentBounds, request, mPath);
    }
};

constexpr std::array<float, 5 * 5> defaultHeightfieldData{ {
    0, 0, 0, 0, 0, // row 0
    0, -25, -25, -25, -25, // row 1
    0, -25, -100, -100, -100, // row 2
    0, -25, -100, -100, -100, // row 3
    0, -25, -100, -100, -100 // row 4
} };

constexpr std::array<btScalar, 5 * 5> defaultHeightfieldDataScalar{ {
    0, 0, 0, 0, 0, // row 0
    0, -25, -25, -25, -25, // row 1
    0, -25, -100, -100, -100, // row 2
    0, -25, -100, -100, -100, // row 3
    0, -25, -100, -100, -100 // row 4
} };

template <std::size_t size>
HeightfieldSurface makeSquareHeightfieldSurface(const std::array<float, size>& values) {
    return HeightfieldSurface{ .mHeights = values.data(), .mSize = static_cast<std::size_t>(std::sqrt(size)) };
}

/// A mesh of the squares of `heights`, 128 to a side, about the middle of them, as the land's are cut.
class HeightMesh {
public:
    explicit HeightMesh(const std::array<btScalar, 5 * 5>& heights) {
        const auto [lowest, highest] = std::ranges::minmax(heights);
        const btScalar middle = (lowest + highest) / 2;
        const auto at = [&](const std::int32_t x, const std::int32_t y) {
            return btVector3(
                (x - 2) * 128, (y - 2) * 128,
                heights[static_cast<std::size_t>(y) * 5 + static_cast<std::size_t>(x)] - middle
            );
        };
        for (std::int32_t y = 0; y < 4; ++y) {
            for (std::int32_t x = 0; x < 4; ++x) {
                const btVector3 low = at(x, y);
                const btVector3 high = at(x + 1, y + 1);
                const btVector3 left = at(x, y + 1);
                const btVector3 right = at(x + 1, y);
                const bool isEven = (x + y) % 2 == 0;
                mTriangles.addTriangle(low, isEven ? high : right, left);
                mTriangles.addTriangle(isEven ? low : left, right, high);
            }
        }
        mMesh = std::make_unique<btBvhTriangleMeshShape>(&mTriangles, true);
        mShape = std::make_unique<btScaledBvhTriangleMeshShape>(mMesh.get(), btVector3(1, 1, 1));
    }

    static std::shared_ptr<const btCollisionShape> make(const std::array<btScalar, 5 * 5>& heights) {
        const auto mesh = std::make_shared<HeightMesh>(heights);
        return { mesh, mesh->mShape.get() };
    }

private:
    btTriangleMesh mTriangles;
    std::unique_ptr<btBvhTriangleMeshShape> mMesh;
    std::unique_ptr<btScaledBvhTriangleMeshShape> mShape;
};

void update(Navigator& navigator, const osg::Vec3f& player) {
    SceneEdit edit = navigator.edit();
    navigator.update(edit, player);
}

void awaitRequired(Navigator& navigator) {
    ASSERT_TRUE(navigator.awaitRequired(std::chrono::minutes(1)).isDone());
}

std::vector<TilePosition> getUsedTiles(const NavMesh& navMesh) {
    std::vector<TilePuts> puts;
    navMesh.collectTiles(puts);
    std::vector<TilePosition> result(puts.size());
    std::ranges::transform(puts, result.begin(), &TilePuts::mTile);
    return result;
}

TEST_F(DetourNavigatorNavigatorTest, find_path_for_empty_should_return_empty) {
    EXPECT_EQ(find(mStart, mEnd, Flag_walk).mStatus, Status::NavMeshNotFound);
    EXPECT_EQ(mPath, std::vector<osg::Vec3f>());
}

TEST_F(DetourNavigatorNavigatorTest, find_path_for_existing_agent_with_no_navmesh_should_throw_exception) {
    ASSERT_TRUE(mNavigator->setWalker(mWalker, mAgentBounds));
    EXPECT_EQ(find(mStart, mEnd, Flag_walk).mStatus, Status::StartPolygonNotFound);
}

/// **An actor is one walker, at the size it last had, however often it is told**, and a size stays while any other has
/// it.
TEST_F(DetourNavigatorNavigatorTest, an_actor_walks_at_the_size_it_last_had) {
    const ObjectId other{ std::size_t{ 2 } };
    AgentBounds taller = mAgentBounds;
    taller.mHalfExtents.z() *= 2;
    const auto getSizes = [&] {
        update(*mNavigator, mPlayerPosition);
        std::vector<AgentBounds> sizes;
        mNavigator->collectSizes(sizes);
        return sizes;
    };
    ASSERT_TRUE(mNavigator->setWalker(mWalker, mAgentBounds));
    ASSERT_TRUE(mNavigator->setWalker(mWalker, mAgentBounds));
    ASSERT_TRUE(mNavigator->setWalker(other, mAgentBounds));
    EXPECT_EQ(getSizes(), std::vector{ mAgentBounds });

    ASSERT_TRUE(mNavigator->setWalker(mWalker, taller));
    EXPECT_EQ(getSizes(), (std::vector{ mAgentBounds, taller })) << "the other still walks at the first";
    mNavigator->removeWalker(other);
    EXPECT_EQ(getSizes(), std::vector{ taller });

    EXPECT_FALSE(mNavigator->setWalker(mWalker, AgentBounds{})) << "no mesh is built for nothing";
    EXPECT_EQ(getSizes(), std::vector<AgentBounds>());
    mNavigator->removeWalker(mWalker);
    EXPECT_EQ(getSizes(), std::vector<AgentBounds>());
}

TEST_F(DetourNavigatorNavigatorTest, update_then_find_path_should_return_path) {
    const HeightfieldSurface surface = makeSquareHeightfieldSurface(defaultHeightfieldData);
    const std::int32_t cellSize = heightfieldTileSize * static_cast<std::int32_t>(surface.mSize - 1);

    ASSERT_TRUE(mNavigator->setWalker(mWalker, mAgentBounds));
    mNavigator->edit().addHeights(mCellPosition, cellSize, surface);
    update(*mNavigator, mPlayerPosition);
    awaitRequired(*mNavigator);

    EXPECT_EQ(find(mStart, mEnd, Flag_walk).mStatus, Status::Success);

    EXPECT_THAT(mPath,
        ElementsAre( //
            Vec3fEq(56.66664886474609375, 460, 0),
            Vec3fEq(460, 56.66664886474609375, 0)))
        << mPath;
}

/// A path says it goes over the pathgrid where one of its links is a part of it: over two floors, 300 across and 200
/// apart, that a link alone joins. In the leg to a checkpoint as in the last.
TEST_F(DetourNavigatorNavigatorTest, find_path_should_say_whether_it_goes_over_the_pathgrid) {
    const auto here = std::make_shared<btBoxShape>(btVector3(150, 150, 100));
    const auto there = std::make_shared<btBoxShape>(btVector3(150, 150, 100));
    const auto at = [](const float x) { return btTransform(btMatrix3x3::getIdentity(), btVector3(x, 250, -100)); };
    const osg::Vec3f thisEnd(200, 250, 0);
    const osg::Vec3f thatEnd(600, 250, 0);
    const Link links[] = { { .mStart = thisEnd, .mEnd = thatEnd, .mArea = AreaType_pathgrid },
        { .mStart = thatEnd, .mEnd = thisEnd, .mArea = AreaType_pathgrid } };

    ASSERT_TRUE(mNavigator->setWalker(mWalker, mAgentBounds));
    mNavigator->edit().add(ObjectId(here.get()), { .mGround = here }, at(150), ObjectPlacement::Placed);
    mNavigator->edit().add(ObjectId(there.get()), { .mGround = there }, at(650), ObjectPlacement::Placed);
    mNavigator->edit().setLinks(ObjectId(&links), links);
    update(*mNavigator, mPlayerPosition);
    mNavigator->awaitAll();

    const osg::Vec3f start(100, 250, 0);
    const osg::Vec3f sameFloor(200, 200, 0);
    const osg::Vec3f otherFloor[] = { { 650, 250, 0 } };
    const auto look = [&](Flags flags, const osg::Vec3f& end, std::span<const osg::Vec3f> checkpoints) {
        return find(start, end, flags, 0.0f, checkpoints);
    };

    const struct {
        const char* mName = nullptr;
        FoundPath mFound;
        Status mStatus = Status::Success;
        bool mOverPathgrid = false;
    } cases[] = {
        { "the link alone leads there", look(Flag_walk | Flag_usePathgrid, otherFloor[0], {}), Status::Success, true },
        { "links are barred", look(Flag_walk, otherFloor[0], {}), Status::PartialPath, false },
        { "the ground leads there", look(Flag_walk | Flag_usePathgrid, sameFloor, {}), Status::Success, false },
        { "over and back for a checkpoint", look(Flag_walk | Flag_usePathgrid, sameFloor, otherFloor), Status::Success,
            true },
        { "over in the leg to a checkpoint alone",
            look(Flag_walk | Flag_usePathgrid, osg::Vec3f(700, 200, 0), otherFloor), Status::Success, true },
    };

    for (const auto& [name, found, status, overPathgrid] : cases) {
        EXPECT_EQ(found.mStatus, status) << name;
        EXPECT_EQ(found.mOverPathgrid, overPathgrid) << name;
    }
}

TEST_F(DetourNavigatorNavigatorTest, find_path_to_the_start_position_should_contain_single_point) {
    const HeightfieldSurface surface = makeSquareHeightfieldSurface(defaultHeightfieldData);
    const std::int32_t cellSize = heightfieldTileSize * static_cast<std::int32_t>(surface.mSize - 1);

    ASSERT_TRUE(mNavigator->setWalker(mWalker, mAgentBounds));
    mNavigator->edit().addHeights(mCellPosition, cellSize, surface);
    update(*mNavigator, mPlayerPosition);
    awaitRequired(*mNavigator);

    EXPECT_EQ(find(mStart, mStart, Flag_walk).mStatus, Status::Success);

    EXPECT_THAT(mPath, ElementsAre(Vec3fEq(56.66666412353515625, 460, 0))) << mPath;
}

/// **The tiles a walker near the player lacks are on the board until they are there**: while the scene is edited no
/// thread builds one.
TEST_F(DetourNavigatorNavigatorTest, the_board_says_how_many_tiles_are_late) {
    mSettings.mWaitUntilMinDistanceToPlayer = 1;
    makeNavigator(&mStore);
    const auto late = [&] {
        const auto block = std::make_unique<Vitals::Block>();
        mBoard->copy(*block);
        return std::ranges::find(block->mFigures, std::string_view("navigation tiles late"), &Vitals::FigureRow::mName)
            ->mValue;
    };
    EXPECT_TRUE(std::isnan(late())) << "nobody has asked yet";

    const HeightfieldSurface surface = makeSquareHeightfieldSurface(defaultHeightfieldData);
    ASSERT_TRUE(mNavigator->setWalker(mWalker, mAgentBounds));
    {
        SceneEdit edit = mNavigator->edit();
        edit.addHeights(mCellPosition, heightfieldTileSize * static_cast<std::int32_t>(surface.mSize - 1), surface);
        mNavigator->update(edit, mPlayerPosition);
        EXPECT_GE(late(), 1.0);
    }
    mNavigator->awaitAll();
    EXPECT_EQ(late(), 0.0);
}

TEST_F(DetourNavigatorNavigatorTest, add_object_should_change_navmesh) {
    mSettings.mWaitUntilMinDistanceToPlayer = 0;
    makeNavigator(&mStore);

    const HeightfieldSurface surface = makeSquareHeightfieldSurface(defaultHeightfieldData);
    const std::int32_t cellSize = heightfieldTileSize * static_cast<std::int32_t>(surface.mSize - 1);

    btBoxShape box(btVector3(20, 20, 100));
    const auto compound = std::make_shared<btCompoundShape>();
    compound->addChildShape(btTransform(btMatrix3x3::getIdentity(), btVector3(0, 0, 0)), &box);

    ASSERT_TRUE(mNavigator->setWalker(mWalker, mAgentBounds));
    mNavigator->edit().addHeights(mCellPosition, cellSize, surface);
    update(*mNavigator, mPlayerPosition);
    mNavigator->awaitAll();

    EXPECT_EQ(find(mStart, mEnd, Flag_walk).mStatus, Status::Success);

    EXPECT_THAT(mPath,
        ElementsAre( //
            Vec3fEq(56.66666412353515625, 460, 0),
            Vec3fEq(460, 56.66666412353515625, 0)))
        << mPath;

    {
        SceneEdit edit = mNavigator->edit();
        edit.add(ObjectId(compound.get()), { .mGround = compound }, mTransform, ObjectPlacement::Placed);
        mNavigator->update(edit, mPlayerPosition);
    }
    mNavigator->awaitAll();

    EXPECT_EQ(find(mStart, mEnd, Flag_walk).mStatus, Status::Success);

    EXPECT_THAT(mPath,
        ElementsAre( //
            Vec3fEq(56.66664886474609375, 460, 0),
            Vec3fEq(181.33331298828125, 215.33331298828125, -45.3333),
            Vec3fEq(215.33331298828125, 181.33331298828125, -45.3333),
            Vec3fEq(460, 56.66664886474609375, 0.0)))
        << mPath;
}

TEST_F(DetourNavigatorNavigatorTest, update_changed_object_should_change_navmesh) {
    const HeightfieldSurface surface = makeSquareHeightfieldSurface(defaultHeightfieldData);
    const std::int32_t cellSize = heightfieldTileSize * static_cast<std::int32_t>(surface.mSize - 1);

    btBoxShape box(btVector3(20, 20, 100));
    const auto compound = std::make_shared<btCompoundShape>();
    compound->addChildShape(btTransform(btMatrix3x3::getIdentity(), btVector3(0, 0, 0)), &box);

    ASSERT_TRUE(mNavigator->setWalker(mWalker, mAgentBounds));
    mNavigator->edit().addHeights(mCellPosition, cellSize, surface);
    mNavigator->edit().add(ObjectId(compound.get()), { .mGround = compound }, mTransform, ObjectPlacement::Placed);
    update(*mNavigator, mPlayerPosition);
    mNavigator->awaitAll();

    EXPECT_EQ(find(mStart, mEnd, Flag_walk).mStatus, Status::Success);

    EXPECT_THAT(mPath,
        ElementsAre( //
            Vec3fEq(56.66664886474609375, 460, 0),
            Vec3fEq(181.33331298828125, 215.33331298828125, -45.3333),
            Vec3fEq(215.33331298828125, 181.33331298828125, -45.3333),
            Vec3fEq(460, 56.66664886474609375, 0.0)))
        << mPath;

    compound->updateChildTransform(0, btTransform(btMatrix3x3::getIdentity(), btVector3(1000, 0, 0)));

    mNavigator->edit().move(ObjectId(compound.get()), mTransform);
    // The step that sees the telling, a step of a paused world, and one that ends a nanosecond of the world's
    // time short of the rest time: the mesh stands as it was built.
    mNavigator->edit().settle(std::chrono::nanoseconds::zero());
    mNavigator->edit().settle(std::chrono::nanoseconds::zero());
    mNavigator->edit().settle(mSettings.mMinUpdateInterval - std::chrono::nanoseconds(1));
    update(*mNavigator, mPlayerPosition);
    mNavigator->awaitAll();

    EXPECT_EQ(find(mStart, mEnd, Flag_walk).mStatus, Status::Success);

    EXPECT_THAT(mPath,
        ElementsAre( //
            Vec3fEq(56.66664886474609375, 460, 0),
            Vec3fEq(181.33331298828125, 215.33331298828125, -45.3333),
            Vec3fEq(215.33331298828125, 181.33331298828125, -45.3333),
            Vec3fEq(460, 56.66664886474609375, 0.0)))
        << mPath;

    mNavigator->edit().settle(std::chrono::nanoseconds(1));
    update(*mNavigator, mPlayerPosition);
    mNavigator->awaitAll();

    EXPECT_EQ(find(mStart, mEnd, Flag_walk).mStatus, Status::Success);

    EXPECT_THAT(mPath,
        ElementsAre( //
            Vec3fEq(56.66664886474609375, 460, 0),
            Vec3fEq(460, 56.66664886474609375, 0)))
        << mPath;
}

TEST_F(DetourNavigatorNavigatorTest, for_overlapping_heightfields_objects_should_use_higher) {
    const auto heightfield1 = HeightMesh::make(defaultHeightfieldDataScalar);

    const std::array<btScalar, 5 * 5> heightfieldData2{ {
        -25, -25, -25, -25, -25, // row 0
        -25, -25, -25, -25, -25, // row 1
        -25, -25, -25, -25, -25, // row 2
        -25, -25, -25, -25, -25, // row 3
        -25, -25, -25, -25, -25 // row 4
    } };
    const auto heightfield2 = HeightMesh::make(heightfieldData2);

    const btTransform transform{ btMatrix3x3::getIdentity(), btVector3(256, 256, -50) };

    ASSERT_TRUE(mNavigator->setWalker(mWalker, mAgentBounds));
    mNavigator->edit().add(
        ObjectId(heightfield1.get()), { .mGround = heightfield1 }, transform, ObjectPlacement::Placed
    );
    mNavigator->edit().add(
        ObjectId(heightfield2.get()), { .mGround = heightfield2 }, transform, ObjectPlacement::Placed
    );
    update(*mNavigator, mPlayerPosition);
    mNavigator->awaitAll();

    EXPECT_EQ(find(mStart, mEnd, Flag_walk).mStatus, Status::Success);

    EXPECT_THAT(mPath,
        ElementsAre( //
            Vec3fEq(56.66664886474609375, 460, 0),
            Vec3fEq(460, 56.66664886474609375, 0)))
        << mPath;
}

constexpr std::array<btScalar, 5 * 5> avoidedHeights{ {
    -25, -25, -25, -25, -25, // row 0
    -25, -25, -25, -25, -25, // row 1
    -25, -25, -25, -25, -25, // row 2
    -25, -25, -25, -25, -25, // row 3
    -25, -25, -25, -25, -25 // row 4
} };

/// The default ground with an avoid area across it: the way from the start to the end goes over four points round the
/// area, and over two where there is none.
ObjectShape makeAvoidedGround() {
    return ObjectShape{ .mGround = HeightMesh::make(defaultHeightfieldDataScalar),
        .mAvoid = HeightMesh::make(avoidedHeights) };
}

TEST_F(DetourNavigatorNavigatorTest, path_should_be_around_avoid_shape) {
    const ObjectShape shape = makeAvoidedGround();

    ASSERT_TRUE(mNavigator->setWalker(mWalker, mAgentBounds));
    mNavigator->edit().add(ObjectId(shape.mGround.get()), shape, mTransform, ObjectPlacement::Placed);
    update(*mNavigator, mPlayerPosition);
    mNavigator->awaitAll();

    EXPECT_EQ(find(mStart, mEnd, Flag_walk).mStatus, Status::Success);

    EXPECT_THAT(mPath,
        ElementsAre( //
            Vec3fEq(56.66664886474609375, 460, 45.3333),
            Vec3fEq(192.6667, 226.6667, 11.3333),
            Vec3fEq(226.6667, 192.6667, 11.3333),
            Vec3fEq(460, 56.66664886474609375, 45.3333)))
        << mPath;

    // Moved up by 50, the ground takes its avoid area along: the same way round, higher by 50
    // to the voxel, which is 11.3 here.
    btTransform lifted = mTransform;
    lifted.getOrigin().setZ(50);
    mNavigator->edit().move(ObjectId(shape.mGround.get()), lifted);
    mNavigator->edit().settle(std::chrono::nanoseconds::zero());
    mNavigator->edit().settle(mSettings.mMinUpdateInterval);
    update(*mNavigator, mPlayerPosition);
    mNavigator->awaitAll();

    EXPECT_EQ(find(mStart, mEnd, Flag_walk).mStatus, Status::Success);

    EXPECT_THAT(mPath,
        ElementsAre( //
            Vec3fEq(56.66664886474609375, 460, 102),
            Vec3fEq(192.666656494140625, 226.6667, 56.666664),
            Vec3fEq(226.6667, 192.666656494140625, 56.666664),
            Vec3fEq(460, 56.66664886474609375, 102)))
        << mPath;
}

/// **An object that is gone holds no avoid area**: one added again under its id with another area leaves alone what
/// was made since where the old area stood, as a shape's freed address is given out again.
TEST_F(DetourNavigatorNavigatorTest, removed_object_should_forget_its_avoid_shape) {
    const ObjectShape here = makeAvoidedGround();
    const ObjectShape away = makeAvoidedGround();
    const std::int32_t firstOwner = 0;
    const std::int32_t secondOwner = 0;
    const ObjectId first(&firstOwner);
    const ObjectId second(&secondOwner);
    const btTransform far(btMatrix3x3::getIdentity(), btVector3(4096, 4096, 0));

    ASSERT_TRUE(mNavigator->setWalker(mWalker, mAgentBounds));
    mNavigator->edit().add(first, here, mTransform, ObjectPlacement::Placed);
    mNavigator->edit().remove(first);
    mNavigator->edit().add(second, here, mTransform, ObjectPlacement::Placed);
    mNavigator->edit().add(first, away, far, ObjectPlacement::Placed);
    update(*mNavigator, mPlayerPosition);
    mNavigator->awaitAll();

    EXPECT_EQ(find(mStart, mEnd, Flag_walk).mStatus, Status::Success);
    EXPECT_EQ(mPath.size(), 4u) << mPath;
}

/// **An object the navigator was never given is nothing to move or to remove**: the scene keeps out what actors walk
/// through, and says of every object alike that it moved or went. The avoid area across the way stays another's.
TEST_F(DetourNavigatorNavigatorTest, object_never_added_should_be_nothing_to_update_or_remove) {
    const ObjectShape ground = makeAvoidedGround();
    const ObjectShape unknown = makeAvoidedGround();
    const std::int32_t owner = 0;
    const std::int32_t unknownOwner = 0;

    ASSERT_TRUE(mNavigator->setWalker(mWalker, mAgentBounds));
    mNavigator->edit().add(ObjectId(&owner), ground, mTransform, ObjectPlacement::Placed);
    update(*mNavigator, mPlayerPosition);
    mNavigator->awaitAll();
    const std::uint64_t revision = mNavigator->getNavMesh(mAgentBounds)->getRevision();

    mNavigator->edit().move(ObjectId(&unknownOwner), mTransform);
    mNavigator->edit().remove(ObjectId(&unknownOwner));
    update(*mNavigator, mPlayerPosition);
    mNavigator->awaitAll();

    EXPECT_EQ(mNavigator->getNavMesh(mAgentBounds)->getRevision(), revision);
    EXPECT_EQ(find(mStart, mEnd, Flag_walk).mStatus, Status::Success);
    EXPECT_EQ(mPath.size(), 4u) << mPath;
}

TEST_F(DetourNavigatorNavigatorTest, path_should_be_over_water_ground_lower_than_water_with_only_swim_flag) {
    std::array<float, 5 * 5> heightfieldData{ {
        -50, -50, -50, -50, 0, // row 0
        -50, -100, -150, -100, -50, // row 1
        -50, -150, -200, -150, -100, // row 2
        -50, -100, -150, -100, -100, // row 3
        0, -50, -100, -100, -100 // row 4
    } };
    const HeightfieldSurface surface = makeSquareHeightfieldSurface(heightfieldData);
    const std::int32_t cellSize = heightfieldTileSize * static_cast<std::int32_t>(surface.mSize - 1);

    ASSERT_TRUE(mNavigator->setWalker(mWalker, mAgentBounds));
    mNavigator->edit().addWater(mCellPosition, cellSize, 300);
    mNavigator->edit().addHeights(mCellPosition, cellSize, surface);
    update(*mNavigator, mPlayerPosition);
    mNavigator->awaitAll();

    mStart.x() = 256;
    mStart.z() = 300;
    mEnd.x() = 256;
    mEnd.z() = 300;

    EXPECT_EQ(find(mStart, mEnd, Flag_swim).mStatus, Status::Success);

    EXPECT_THAT(mPath,
        ElementsAre( //
            Vec3fEq(256, 460, 181.333328), Vec3fEq(256, 56.66664886474609375, 181.333328)))
        << mPath;
}

TEST_F(DetourNavigatorNavigatorTest, path_should_be_over_water_when_ground_cross_water_with_swim_and_walk_flags) {
    std::array<float, 7 * 7> heightfieldData{ {
        0, 0, 0, 0, 0, 0, 0, // row 0
        0, -100, -100, -100, -100, -100, 0, // row 1
        0, -100, -150, -150, -150, -100, 0, // row 2
        0, -100, -150, -200, -150, -100, 0, // row 3
        0, -100, -150, -150, -150, -100, 0, // row 4
        0, -100, -100, -100, -100, -100, 0, // row 5
        0, 0, 0, 0, 0, 0, 0 // row 6
    } };
    const HeightfieldSurface surface = makeSquareHeightfieldSurface(heightfieldData);
    const std::int32_t cellSize = heightfieldTileSize * static_cast<std::int32_t>(surface.mSize - 1);

    ASSERT_TRUE(mNavigator->setWalker(mWalker, mAgentBounds));
    mNavigator->edit().addWater(mCellPosition, cellSize, -25);
    mNavigator->edit().addHeights(mCellPosition, cellSize, surface);
    update(*mNavigator, mPlayerPosition);
    mNavigator->awaitAll();

    mStart.x() = 256;
    mEnd.x() = 256;

    EXPECT_EQ(find(mStart, mEnd, Flag_swim | Flag_walk).mStatus, Status::Success);

    EXPECT_THAT(mPath,
        ElementsAre( //
            Vec3fEq(256, 460, -128.6211), Vec3fEq(256, 56.66664886474609375, -30.5632)))
        << mPath;
}

TEST_F(
    DetourNavigatorNavigatorTest,
    path_should_be_over_water_when_ground_cross_water_with_max_int_cells_size_and_swim_and_walk_flags
) {
    std::array<float, 7 * 7> heightfieldData{ {
        0, 0, 0, 0, 0, 0, 0, // row 0
        0, -100, -100, -100, -100, -100, 0, // row 1
        0, -100, -150, -150, -150, -100, 0, // row 2
        0, -100, -150, -200, -150, -100, 0, // row 3
        0, -100, -150, -150, -150, -100, 0, // row 4
        0, -100, -100, -100, -100, -100, 0, // row 5
        0, 0, 0, 0, 0, 0, 0 // row 6
    } };
    const HeightfieldSurface surface = makeSquareHeightfieldSurface(heightfieldData);
    const std::int32_t cellSize = heightfieldTileSize * static_cast<std::int32_t>(surface.mSize - 1);

    ASSERT_TRUE(mNavigator->setWalker(mWalker, mAgentBounds));
    mNavigator->edit().addHeights(mCellPosition, cellSize, surface);
    mNavigator->edit().addWater(mCellPosition, std::numeric_limits<std::int32_t>::max(), -25);
    update(*mNavigator, mPlayerPosition);
    mNavigator->awaitAll();

    mStart.x() = 256;
    mEnd.x() = 256;

    EXPECT_EQ(find(mStart, mEnd, Flag_swim | Flag_walk).mStatus, Status::Success);

    EXPECT_THAT(mPath, ElementsAre(Vec3fEq(256, 460, -128.6211), Vec3fEq(256, 56.66664886474609375, -30.5632)))
        << mPath;
}

TEST_F(DetourNavigatorNavigatorTest, path_should_be_over_ground_when_ground_cross_water_with_only_walk_flag) {
    std::array<float, 7 * 7> heightfieldData{ {
        0, 0, 0, 0, 0, 0, 0, // row 0
        0, -100, -100, -100, -100, -100, 0, // row 1
        0, -100, -150, -150, -150, -100, 0, // row 2
        0, -100, -150, -200, -150, -100, 0, // row 3
        0, -100, -150, -150, -150, -100, 0, // row 4
        0, -100, -100, -100, -100, -100, 0, // row 5
        0, 0, 0, 0, 0, 0, 0 // row 6
    } };
    const HeightfieldSurface surface = makeSquareHeightfieldSurface(heightfieldData);
    const std::int32_t cellSize = heightfieldTileSize * static_cast<std::int32_t>(surface.mSize - 1);

    ASSERT_TRUE(mNavigator->setWalker(mWalker, mAgentBounds));
    mNavigator->edit().addWater(mCellPosition, cellSize, -25);
    mNavigator->edit().addHeights(mCellPosition, cellSize, surface);
    update(*mNavigator, mPlayerPosition);
    mNavigator->awaitAll();

    mStart.x() = 256;
    mEnd.x() = 256;

    EXPECT_EQ(find(mStart, mEnd, Flag_walk).mStatus, Status::Success);

    EXPECT_THAT(mPath,
        ElementsAre( //
            Vec3fEq(256, 460, -128.6211), Vec3fEq(256, 56.66664886474609375, -30.5632)))
        << mPath;
}

TEST_F(DetourNavigatorNavigatorTest, update_object_remove_and_update_then_find_path_should_return_path) {
    const auto heightfield = HeightMesh::make(defaultHeightfieldDataScalar);

    const btTransform transform{ btMatrix3x3::getIdentity(), btVector3(256, 256, -50) };

    ASSERT_TRUE(mNavigator->setWalker(mWalker, mAgentBounds));
    mNavigator->edit().add(ObjectId(heightfield.get()), { .mGround = heightfield }, transform, ObjectPlacement::Placed);
    update(*mNavigator, mPlayerPosition);
    mNavigator->awaitAll();

    mNavigator->edit().remove(ObjectId(heightfield.get()));
    update(*mNavigator, mPlayerPosition);
    mNavigator->awaitAll();

    mNavigator->edit().add(ObjectId(heightfield.get()), { .mGround = heightfield }, transform, ObjectPlacement::Placed);
    update(*mNavigator, mPlayerPosition);
    mNavigator->awaitAll();

    EXPECT_EQ(find(mStart, mEnd, Flag_walk).mStatus, Status::Success);

    EXPECT_THAT(mPath,
        ElementsAre( //
            Vec3fEq(56.66664886474609375, 460, 0),
            Vec3fEq(460, 56.66664886474609375, 0)))
        << mPath;
}

TEST_F(DetourNavigatorNavigatorTest, update_heightfield_remove_and_update_then_find_path_should_return_path) {
    const HeightfieldSurface surface = makeSquareHeightfieldSurface(defaultHeightfieldData);
    const std::int32_t cellSize = heightfieldTileSize * static_cast<std::int32_t>(surface.mSize - 1);

    ASSERT_TRUE(mNavigator->setWalker(mWalker, mAgentBounds));
    mNavigator->edit().addHeights(mCellPosition, cellSize, surface);
    update(*mNavigator, mPlayerPosition);
    mNavigator->awaitAll();

    mNavigator->edit().removeHeights(mCellPosition);
    update(*mNavigator, mPlayerPosition);
    mNavigator->awaitAll();

    mNavigator->edit().addHeights(mCellPosition, cellSize, surface);
    update(*mNavigator, mPlayerPosition);
    mNavigator->awaitAll();

    EXPECT_EQ(find(mStart, mEnd, Flag_walk).mStatus, Status::Success);

    EXPECT_THAT(mPath,
        ElementsAre( //
            Vec3fEq(56.66664886474609375, 460, 0),
            Vec3fEq(460, 56.66664886474609375, 0)))
        << mPath;
}

TEST_F(DetourNavigatorNavigatorTest, update_then_find_random_point_around_circle_should_return_position) {
    const std::array<float, 6 * 6> heightfieldData{ {
        0, 0, 0, 0, 0, 0, // row 0
        0, -25, -25, -25, -25, -25, // row 1
        0, -25, -1000, -1000, -100, -100, // row 2
        0, -25, -1000, -1000, -100, -100, // row 3
        0, -25, -100, -100, -100, -100, // row 4
        0, -25, -100, -100, -100, -100 // row 5
    } };
    const HeightfieldSurface surface = makeSquareHeightfieldSurface(heightfieldData);
    const std::int32_t cellSize = heightfieldTileSize * static_cast<std::int32_t>(surface.mSize - 1);

    ASSERT_TRUE(mNavigator->setWalker(mWalker, mAgentBounds));
    mNavigator->edit().addHeights(mCellPosition, cellSize, surface);
    update(*mNavigator, mPlayerPosition);
    mNavigator->awaitAll();

    // Draws of the test's own: what a distribution makes of a seed is each standard library's.
    const auto low
        = findRandomPointAroundCircle(*mNavigator, mAgentBounds, mStart, 100.0, Flag_walk, [] { return 0.25f; });
    const auto high
        = findRandomPointAroundCircle(*mNavigator, mAgentBounds, mStart, 100.0, Flag_walk, [] { return 0.75f; });
    ASSERT_TRUE(low.has_value());
    ASSERT_TRUE(high.has_value());
    EXPECT_THAT(*low, Vec3fEq(155.8333, 500.0833, -24.7917)) << *low;
    EXPECT_THAT(*high, Vec3fEq(59.7034, 389.3054, -1.5184)) << *high;
}

TEST_F(DetourNavigatorNavigatorTest, multiple_threads_should_lock_tiles) {
    mSettings.mAsyncNavMeshUpdaterThreads = 2;
    makeNavigator(&mStore);

    const HeightfieldSurface surface = makeSquareHeightfieldSurface(defaultHeightfieldData);
    const std::int32_t cellSize = heightfieldTileSize * static_cast<std::int32_t>(surface.mSize - 1);
    const btVector3 shift(256, 256, 0);

    std::vector<std::shared_ptr<const btBoxShape>> boxes;
    std::generate_n(std::back_inserter(boxes), 100, [] {
        return std::make_shared<btBoxShape>(btVector3(20, 20, 100));
    });

    ASSERT_TRUE(mNavigator->setWalker(mWalker, mAgentBounds));

    mNavigator->edit().addHeights(mCellPosition, cellSize, surface);

    for (std::size_t i = 0; i < boxes.size(); ++i) {
        const btScalar diameter = static_cast<btScalar>(i) * 10;
        const btTransform transform(
            btMatrix3x3::getIdentity(), btVector3(shift.x() + diameter, shift.y() + diameter, diameter)
        );
        mNavigator->edit().add(ObjectId(boxes[i].get()), { .mGround = boxes[i] }, transform, ObjectPlacement::Placed);
    }

    for (std::size_t i = 0; i < boxes.size(); ++i) {
        const btScalar diameter = static_cast<btScalar>(i) * 10 + 1;
        const btTransform transform(
            btMatrix3x3::getIdentity(), btVector3(shift.x() + diameter, shift.y() + diameter, diameter)
        );
        mNavigator->edit().move(ObjectId(boxes[i].get()), transform);
    }

    mNavigator->edit().settle(std::chrono::nanoseconds::zero());
    mNavigator->edit().settle(mSettings.mMinUpdateInterval);
    update(*mNavigator, mPlayerPosition);
    mNavigator->awaitAll();

    EXPECT_EQ(find(mStart, mEnd, Flag_walk).mStatus, Status::Success);

    EXPECT_THAT(mPath,
        ElementsAre( //
            Vec3fEq(56.66664886474609375, 460, 0),
            Vec3fEq(181.33331298828125, 215.33331298828125, -45.3333),
            Vec3fEq(215.33331298828125, 181.33331298828125, -45.3333),
            Vec3fEq(460, 56.66664886474609375, 0)))
        << mPath;
}

TEST_F(DetourNavigatorNavigatorTest, update_then_raycast_should_return_position) {
    const HeightfieldSurface surface = makeSquareHeightfieldSurface(defaultHeightfieldData);
    const std::int32_t cellSize = heightfieldTileSize * static_cast<std::int32_t>(surface.mSize - 1);

    ASSERT_TRUE(mNavigator->setWalker(mWalker, mAgentBounds));
    mNavigator->edit().addHeights(mCellPosition, cellSize, surface);
    update(*mNavigator, mPlayerPosition);
    mNavigator->awaitAll();

    const osg::Vec3f start(57, 460, 1);
    const osg::Vec3f end(460, 57, 1);
    const auto result = raycast(*mNavigator, mAgentBounds, start, end, Flag_walk);

    ASSERT_THAT(result, Optional(Vec3fEq(end.x(), end.y(), -0.0471))) << (result ? *result : osg::Vec3f());
}

/// Told of again before it has rested, however often, an object leaves the mesh as it was. Once left alone it does not.
TEST_F(DetourNavigatorNavigatorTest, an_object_that_goes_on_moving_should_not_change_the_mesh) {
    const HeightfieldSurface surface = makeSquareHeightfieldSurface(defaultHeightfieldData);
    const std::int32_t cellSize = heightfieldTileSize * static_cast<std::int32_t>(surface.mSize - 1);
    const auto box = std::make_shared<btBoxShape>(btVector3(20, 20, 100));

    ASSERT_TRUE(mNavigator->setWalker(mWalker, mAgentBounds));
    mNavigator->edit().addHeights(mCellPosition, cellSize, surface);
    mNavigator->edit().add(ObjectId(box.get()), { .mGround = box }, mTransform, ObjectPlacement::Placed);
    update(*mNavigator, mPlayerPosition);
    mNavigator->awaitAll();
    const std::uint64_t revision = mNavigator->getNavMesh(mAgentBounds)->getRevision();

    for (std::int32_t n = 1; n <= 10; ++n) {
        const btTransform turned(btQuaternion(btVector3(0, 0, 1), n * osg::PI / 10), mTransform.getOrigin());
        mNavigator->edit().move(ObjectId(box.get()), turned);
        mNavigator->edit().settle(mSettings.mMinUpdateInterval);
        update(*mNavigator, mPlayerPosition);
        mNavigator->awaitAll();
    }
    EXPECT_EQ(mNavigator->getNavMesh(mAgentBounds)->getRevision(), revision);

    mNavigator->edit().settle(mSettings.mMinUpdateInterval);
    update(*mNavigator, mPlayerPosition);
    mNavigator->awaitAll();
    EXPECT_GT(mNavigator->getNavMesh(mAgentBounds)->getRevision(), revision);
}

TEST_F(DetourNavigatorNavigatorTest, should_provide_path_over_flat_heightfield) {
    const HeightfieldPlane plane{ 100 };
    const std::int32_t cellSize = heightfieldTileSize * 4;

    ASSERT_TRUE(mNavigator->setWalker(mWalker, mAgentBounds));
    mNavigator->edit().addHeights(mCellPosition, cellSize, plane);
    update(*mNavigator, mPlayerPosition);
    awaitRequired(*mNavigator);

    EXPECT_EQ(find(mStart, mEnd, Flag_walk).mStatus, Status::Success);

    EXPECT_THAT(mPath,
        ElementsAre( //
            Vec3fEq(56.66664886474609375, 460, 102), Vec3fEq(460, 56.66664886474609375, 102)))
        << mPath;
}

TEST_F(DetourNavigatorNavigatorTest, for_not_reachable_destination_find_path_should_provide_partial_path) {
    const HeightfieldSurface surface = makeSquareHeightfieldSurface(defaultHeightfieldData);
    const std::int32_t cellSize = heightfieldTileSize * static_cast<std::int32_t>(surface.mSize - 1);

    btBoxShape box(btVector3(200, 200, 1000));
    const auto compound = std::make_shared<btCompoundShape>();
    compound->addChildShape(btTransform(btMatrix3x3::getIdentity(), btVector3(204, -204, 0)), &box);

    ASSERT_TRUE(mNavigator->setWalker(mWalker, mAgentBounds));
    mNavigator->edit().addHeights(mCellPosition, cellSize, surface);
    mNavigator->edit().add(ObjectId(compound.get()), { .mGround = compound }, mTransform, ObjectPlacement::Placed);
    update(*mNavigator, mPlayerPosition);
    mNavigator->awaitAll();

    EXPECT_EQ(find(mStart, mEnd, Flag_walk).mStatus, Status::PartialPath);
    EXPECT_EQ(mPath, std::vector<osg::Vec3f>()) << "the goal was asked for";

    EXPECT_EQ(find(mStart, mEnd, Flag_walk, 0.0f, {}, Reach::Nearest).mStatus, Status::PartialPath);
    EXPECT_THAT(mPath,
        ElementsAre( //
            Vec3fEq(56.66664886474609375, 460, 0), Vec3fEq(222, 290, -68.66674)))
        << mPath;
}

TEST_F(DetourNavigatorNavigatorTest, end_tolerance_should_extent_available_destinations) {
    const HeightfieldSurface surface = makeSquareHeightfieldSurface(defaultHeightfieldData);
    const std::int32_t cellSize = heightfieldTileSize * static_cast<std::int32_t>(surface.mSize - 1);

    btBoxShape box(btVector3(100, 100, 1000));
    const auto compound = std::make_shared<btCompoundShape>();
    compound->addChildShape(btTransform(btMatrix3x3::getIdentity(), btVector3(204, -204, 0)), &box);

    ASSERT_TRUE(mNavigator->setWalker(mWalker, mAgentBounds));
    mNavigator->edit().addHeights(mCellPosition, cellSize, surface);
    mNavigator->edit().add(ObjectId(compound.get()), { .mGround = compound }, mTransform, ObjectPlacement::Placed);
    update(*mNavigator, mPlayerPosition);
    mNavigator->awaitAll();

    // The end is looked for in a box four half extents wide, 4 * 29 = 116 units, and the tolerance wider. Without one,
    // or with too short a one, the box misses the ground nearest the end, and the path ends at ground farther off.
    for (const float endTolerance : { 0.0f, 10.0f }) {
        SCOPED_TRACE(endTolerance);
        EXPECT_EQ(find(mStart, mEnd, Flag_walk, endTolerance).mStatus, Status::Success);
        EXPECT_THAT(mPath,
            ElementsAre( //
                Vec3fEq(56.66664886474609375, 460, 0),
                Vec3fEq(324, 188.000030517578125, -45.999992)))
            << mPath;
    }

    EXPECT_EQ(find(mStart, mEnd, Flag_walk, 50.0f).mStatus, Status::Success);

    EXPECT_THAT(mPath,
        ElementsAre( //
            Vec3fEq(56.66664886474609375, 460, 0),
            Vec3fEq(305.999969482421875, 56.66664886474609375, 0.0)))
        << mPath;
}

/// **The mesh has as many tiles as it has room for, never more, and none of a cell that is not loaded.** The widest
/// circle of whole tiles with at most 1,024 of them has a radius of 18 and 1,009 tiles. Three cells a side of 8,192 are
/// tiles -12 to 21, as one is 725.3 to a side: 842 of the circle's.
TEST_F(DetourNavigatorNavigatorTest, a_mesh_covers_the_circle_round_the_player_that_is_loaded) {
    const auto size = static_cast<float>((1 << 22) - 1);
    const auto ground = std::make_shared<btBoxShape>(btVector3(size, size, 1));
    const osg::Vec3f playerPosition(32, 1024, 0);
    ASSERT_TRUE(mNavigator->setWalker(mWalker, mAgentBounds));

    const struct {
        std::optional<CellGridBounds> mBounds;
        std::size_t mTiles = 0;
        TilePosition mLowest;
        TilePosition mHighest;
    } cases[] = {
        { std::nullopt, 1009, { -18, -17 }, { 18, 19 } },
        { CellGridBounds{ .mCenter = osg::Vec2i(0, 0), .mHalfSize = 1, .mCellSize = 8192 }, 842, { -12, -12 },
            { 18, 19 } },
    };

    for (const auto& [bounds, count, lowest, highest] : cases) {
        SCOPED_TRACE(count);
        {
            SceneEdit edit = mNavigator->edit();
            mNavigator->enter(edit, mWorldspace, bounds);
            edit.add(
                ObjectId(ground.get()), { .mGround = ground }, btTransform::getIdentity(), ObjectPlacement::Placed
            );
            mNavigator->update(edit, playerPosition);
        }
        mNavigator->awaitAll();

        const std::vector<TilePosition> tiles = getUsedTiles(*mNavigator->getNavMesh(mAgentBounds));
        ASSERT_EQ(tiles.size(), count);
        TilePosition least = tiles.front();
        TilePosition most = tiles.front();
        for (const TilePosition& tile : tiles) {
            least = TilePosition(std::min(least.x(), tile.x()), std::min(least.y(), tile.y()));
            most = TilePosition(std::max(most.x(), tile.x()), std::max(most.y(), tile.y()));
        }
        EXPECT_EQ(least, lowest);
        EXPECT_EQ(most, highest);
    }
}

/// **A tile is built once: the cache answers the next to ask, and the store the next session**, one with nothing to
/// walk on like any other. **One that holds what moved asks for nothing and leaves nothing**, as its ground is one
/// moment's, and one that could not be built leaves nothing and is asked for again.
TEST_F(DetourNavigatorNavigatorTest, a_tile_is_kept_unless_it_holds_what_moved) {
    mSettings.mMaxTilesNumber = 1;
    const auto floor = std::make_shared<btBoxShape>(btVector3(300, 300, 10));
    const auto pebble = std::make_shared<btBoxShape>(btVector3(10, 10, 10));

    const struct {
        const char* mName;
        std::shared_ptr<const btBoxShape> mShape;
        ObjectPlacement mPlacement;
        float mHeight;
        bool mIsWalkable;
        std::size_t mAsked;
        std::size_t mKept;
    } cases[] = {
        { "placed", floor, ObjectPlacement::Placed, 0, true, 1, 1 },
        { "with nothing to walk on", pebble, ObjectPlacement::Placed, 0, false, 1, 1 },
        { "moved", floor, ObjectPlacement::Moved, 0, true, 0, 0 },
        { "too high to count in voxels", floor, ObjectPlacement::Placed, 1e9f, false, 1, 0 },
    };

    for (const auto& [name, shape, placement, height, isWalkable, asked, kept] : cases) {
        SCOPED_TRACE(name);
        const btTransform middle(btMatrix3x3::getIdentity(), btVector3(362, 362, height));
        const std::filesystem::path folder = TestingOpenMW::currentTestDirPath() / name;
        for (const bool isFirst : { true, false }) {
            SCOPED_TRACE(isFirst ? "the first session" : "the next");
            TileStore store(mThreads, mDisk, folder);
            Vitals::Board board{ std::span<std::byte>() };
            Navigator navigator(mThreads, board, mSettings, &store, mBudget);
            ASSERT_TRUE(navigator.setWalker(mWalker, mAgentBounds));
            navigator.edit().add(ObjectId(shape.get()), { .mGround = shape }, middle, placement);
            update(navigator, mPlayerPosition);
            navigator.awaitAll();
            EXPECT_EQ(getUsedTiles(*navigator.getNavMesh(mAgentBounds)).size(), isWalkable ? 1u : 0u);

            TileCacheStats stats = navigator.getStats().mTiles;
            EXPECT_EQ(stats.mAsked, asked);
            EXPECT_EQ(stats.mFound, isFirst ? 0 : kept);
            EXPECT_EQ(stats.mBuilt, isFirst ? kept : 0) << "a tile the store answered is not written again";
            EXPECT_EQ(stats.mPacks.mSize, kept);
            EXPECT_EQ(store.getStats().mFound, isFirst ? 0 : kept);

            navigator.edit().add(ObjectId(shape.get()), { .mGround = shape }, middle, placement);
            update(navigator, mPlayerPosition);
            navigator.awaitAll();
            stats = navigator.getStats().mTiles;
            EXPECT_EQ(stats.mAsked, 2 * asked);
            EXPECT_EQ(stats.mFound, isFirst ? kept : 2 * kept);
            EXPECT_EQ(store.getStats().mFound, isFirst ? 0 : kept) << "the cache answered";
            store.flush();
        }
    }
}

/// **A wait ends once the tiles near the player are there, and tells how many it waits on.**
TEST_F(DetourNavigatorNavigatorTest, a_wait_tells_how_many_tiles_are_left) {
    ASSERT_TRUE(mNavigator->setWalker(mWalker, mAgentBounds));
    EXPECT_TRUE(mNavigator->awaitRequired(std::chrono::milliseconds::zero()).isDone()) << "nothing was asked for";

    mNavigator->edit().addHeights(mCellPosition, 8192, HeightfieldPlane{ 0 });
    update(*mNavigator, osg::Vec3f(4096, 4096, 0));
    Threads::JobProgress progress = mNavigator->awaitRequired(std::chrono::milliseconds::zero());
    EXPECT_GT(progress.mCount, 0u);
    std::uint32_t made = progress.mMade;
    while (!progress.isDone()) {
        progress = mNavigator->awaitRequired(std::chrono::milliseconds(1));
        EXPECT_GE(progress.mMade, made);
        made = progress.mMade;
    }
    // A cell of 8,192 is 11.3 tiles of 725.33 to a side.
    EXPECT_EQ(getUsedTiles(*mNavigator->getNavMesh(mAgentBounds)).size(), 12u * 12u);
}

/// **Another worldspace has none of the ground of the one before**, though a thread was building it as the player left.
TEST_F(DetourNavigatorNavigatorTest, another_worldspace_starts_empty) {
    ASSERT_TRUE(mNavigator->setWalker(mWalker, mAgentBounds));
    const ESM::RefId other = ESM::RefId::stringRefId("another");
    for (std::int32_t i = 0; i < 20; ++i) {
        {
            SceneEdit edit = mNavigator->edit();
            mNavigator->enter(edit, mWorldspace, std::nullopt);
            edit.addHeights(mCellPosition, 2048, HeightfieldPlane{ static_cast<float>(i) });
            mNavigator->update(edit, mPlayerPosition);
        }
        std::this_thread::sleep_for(std::chrono::microseconds(50 * i));
        {
            SceneEdit edit = mNavigator->edit();
            mNavigator->enter(edit, other, std::nullopt);
            mNavigator->update(edit, mPlayerPosition);
        }
        mNavigator->awaitAll();
        ASSERT_EQ(getUsedTiles(*mNavigator->getNavMesh(mAgentBounds)), std::vector<TilePosition>());
    }
}

/// **A wait ends after one size took another's place, with no update between**: the mesh of the one that left is taken
/// down by the thread, which sleeps when nothing is left to build. A wait that never ends is woken by the update here,
/// so the test fails and does not hang.
TEST_F(DetourNavigatorNavigatorTest, a_size_that_takes_anothers_place_leaves_nothing_to_wait_for) {
    ASSERT_TRUE(mNavigator->setWalker(mWalker, mAgentBounds));
    mNavigator->edit().addHeights(mCellPosition, 8192, HeightfieldPlane{ 0 });
    update(*mNavigator, mPlayerPosition);
    mNavigator->awaitAll();

    AgentBounds taller = mAgentBounds;
    taller.mHalfExtents.z() *= 2;
    ASSERT_TRUE(mNavigator->setWalker(mWalker, taller));
    std::future<void> waited = std::async(std::launch::async, [&] { mNavigator->awaitAll(); });
    EXPECT_EQ(waited.wait_for(std::chrono::seconds(5)), std::future_status::ready);
    update(*mNavigator, mPlayerPosition);
    waited.get();
}

/// **A size has a mesh while a walker of it is there**, and there are at most 32 at once.
TEST_F(DetourNavigatorNavigatorTest, a_size_has_a_mesh_while_it_has_walkers) {
    const auto sized = [](const std::int32_t size) {
        const float half = static_cast<float>(size) * 12;
        return AgentBounds{ .mShapeType = CollisionShapeType::Aabb, .mHalfExtents = { 29, 29, half } };
    };
    const auto getActor = [](const std::int32_t size) { return ObjectId(static_cast<std::size_t>(size)); };
    for (std::int32_t size = 1; size <= 32; ++size) {
        ASSERT_TRUE(mNavigator->setWalker(getActor(size), sized(size))) << size;
    }
    EXPECT_FALSE(mNavigator->setWalker(getActor(33), sized(33)));
    std::vector<AgentBounds> sizes;
    mNavigator->collectSizes(sizes);
    EXPECT_EQ(sizes.size(), 32u);

    mNavigator->removeWalker(getActor(7));
    EXPECT_NE(mNavigator->getNavMesh(sized(7)), nullptr) << "until the next update";
    update(*mNavigator, mPlayerPosition);
    EXPECT_EQ(mNavigator->getNavMesh(sized(7)), nullptr);
    EXPECT_TRUE(mNavigator->setWalker(getActor(33), sized(33)));
}

/// **A tile that all has gone from is walked on no more**, with ground on both sides that keeps it in the loaded range.
TEST_F(DetourNavigatorNavigatorTest, a_tile_everything_has_gone_from_is_empty) {
    ASSERT_TRUE(mNavigator->setWalker(mWalker, mAgentBounds));
    const float side = getRealTileSize(mSettings.mRecast);
    const auto shape = std::make_shared<btBoxShape>(btVector3(100, 100, 10));
    const std::array<std::int32_t, 3> places{ -2, 0, 2 };
    {
        SceneEdit edit = mNavigator->edit();
        for (const std::int32_t& place : places) {
            const btVector3 middle((static_cast<float>(place) + 0.5f) * side, 0.5f * side, 0);
            edit.add(
                ObjectId(&place), { .mGround = shape }, btTransform(btMatrix3x3::getIdentity(), middle),
                ObjectPlacement::Placed
            );
        }
        mNavigator->update(edit, mPlayerPosition);
    }
    mNavigator->awaitAll();
    const std::shared_ptr<const NavMesh> mesh = mNavigator->getNavMesh(mAgentBounds);
    EXPECT_THAT(getUsedTiles(*mesh), UnorderedElementsAre(TilePosition(-2, 0), TilePosition(0, 0), TilePosition(2, 0)));

    mNavigator->edit().remove(ObjectId(&places[1]));
    update(*mNavigator, mPlayerPosition);
    mNavigator->awaitAll();
    EXPECT_THAT(getUsedTiles(*mesh), UnorderedElementsAre(TilePosition(-2, 0), TilePosition(2, 0)));
}

/// **A wait stands on a tile that was found empty and that ground has come to since**, as where a game begins over one
/// that has just been cleared, with a job left to run in between.
TEST_F(DetourNavigatorNavigatorTest, a_wait_stands_on_an_empty_tile_that_ground_came_to) {
    const HeightfieldPlane plane{ 0 };
    ASSERT_TRUE(mNavigator->setWalker(mWalker, mAgentBounds));
    {
        // The threads gather once the edit has ended, and find nothing.
        SceneEdit edit = mNavigator->edit();
        edit.addHeights(mCellPosition, 8192, plane);
        mNavigator->update(edit, mPlayerPosition);
        edit.removeHeights(mCellPosition);
    }
    mNavigator->awaitAll();
    {
        SceneEdit edit = mNavigator->edit();
        edit.addHeights(mCellPosition, 8192, plane);
        mNavigator->update(edit, mPlayerPosition);
    }
    awaitRequired(*mNavigator);
    EXPECT_EQ(find(mStart, mEnd, Flag_walk).mStatus, Status::Success);
}

/// A wait inside an edit would never end, as the threads wait for the edit.
TEST_F(DetourNavigatorNavigatorTest, a_wait_inside_an_edit_dies) {
    TestingOpenMW::expectAssertDies(
        [&] {
            const SceneEdit edit = mNavigator->edit();
            mNavigator->awaitAll();
        },
        "the threads waited for wait for the edit"
    );
}

/// **A navigator that is off takes the scene and every walker, and has no mesh.**
TEST_F(DetourNavigatorNavigatorTest, one_that_is_off_has_no_mesh) {
    mSettings.mEnabled = false;
    makeNavigator(nullptr);
    EXPECT_TRUE(mNavigator->setWalker(mWalker, mAgentBounds));
    mNavigator->edit().addHeights(mCellPosition, 8192, HeightfieldPlane{ 0 });
    update(*mNavigator, mPlayerPosition);
    EXPECT_TRUE(mNavigator->awaitRequired(std::chrono::minutes(1)).isDone());
    mNavigator->awaitAll();
    EXPECT_EQ(mNavigator->getNavMesh(mAgentBounds), nullptr);
}

TEST_F(DetourNavigatorNavigatorTest, find_path_should_return_path_around_steep_mountains) {
    const std::array<float, 5 * 5> heightfieldData{ {
        0, 0, 0, 0, 0, // row 0
        0, 0, 0, 0, 0, // row 1
        0, 0, 1000, 0, 0, // row 2
        0, 0, 1000, 0, 0, // row 3
        0, 0, 0, 0, 0 // row 4
    } };
    const HeightfieldSurface surface = makeSquareHeightfieldSurface(heightfieldData);
    const std::int32_t cellSize = heightfieldTileSize * static_cast<std::int32_t>(surface.mSize - 1);

    ASSERT_TRUE(mNavigator->setWalker(mWalker, mAgentBounds));
    mNavigator->edit().addHeights(mCellPosition, cellSize, surface);
    update(*mNavigator, mPlayerPosition);
    mNavigator->awaitAll();

    const osg::Vec3f start(56, 56, 12);
    const osg::Vec3f end(464, 464, 12);

    EXPECT_EQ(find(start, end, Flag_walk).mStatus, Status::Success);

    EXPECT_THAT(mPath,
        ElementsAre( //
            Vec3fEq(56.66664886474609375, 56.66664886474609375, 11.33333301544189453125),
            Vec3fEq(396.666656494140625, 79.33331298828125, 11.33333301544189453125),
            Vec3fEq(430.666656494140625, 113.33331298828125, 11.33333301544189453125),
            Vec3fEq(463.999969482421875, 463.999969482421875, 11.33333301544189453125)))
        << mPath;
}

TEST_F(DetourNavigatorNavigatorTest, find_path_should_return_path_around_steep_cliffs) {
    const std::array<float, 5 * 5> heightfieldData{ {
        0, 0, 0, 0, 0, // row 0
        0, 0, 0, 0, 0, // row 1
        0, 0, -1000, 0, 0, // row 2
        0, 0, -1000, 0, 0, // row 3
        0, 0, 0, 0, 0 // row 4
    } };
    const HeightfieldSurface surface = makeSquareHeightfieldSurface(heightfieldData);
    const std::int32_t cellSize = heightfieldTileSize * static_cast<std::int32_t>(surface.mSize - 1);

    ASSERT_TRUE(mNavigator->setWalker(mWalker, mAgentBounds));
    mNavigator->edit().addHeights(mCellPosition, cellSize, surface);
    update(*mNavigator, mPlayerPosition);
    mNavigator->awaitAll();

    const osg::Vec3f start(56, 56, 12);
    const osg::Vec3f end(464, 464, 12);

    EXPECT_EQ(find(start, end, Flag_walk).mStatus, Status::Success);

    EXPECT_THAT(mPath,
        ElementsAre( //
            Vec3fEq(56.66664886474609375, 56.66664886474609375, 11.333268),
            Vec3fEq(385.33331298828125, 79.33331298828125, 11.333268),
            Vec3fEq(430.666656494140625, 124.66664886474609375, 11.333268),
            Vec3fEq(463.999969482421875, 463.999969482421875, 11.333268)))
        << mPath;
}

TEST_F(DetourNavigatorNavigatorTest, find_path_should_return_path_with_checkpoints) {
    const std::array<float, 5 * 5> heightfieldData{ {
        0, 0, 0, 0, 0, // row 0
        0, 0, 0, 0, 0, // row 1
        0, 0, 1000, 0, 0, // row 2
        0, 0, 1000, 0, 0, // row 3
        0, 0, 0, 0, 0 // row 4
    } };
    const HeightfieldSurface surface = makeSquareHeightfieldSurface(heightfieldData);
    const std::int32_t cellSize = heightfieldTileSize * static_cast<std::int32_t>(surface.mSize - 1);

    ASSERT_TRUE(mNavigator->setWalker(mWalker, mAgentBounds));
    mNavigator->edit().addHeights(mCellPosition, cellSize, surface);
    update(*mNavigator, mPlayerPosition);
    mNavigator->awaitAll();

    const std::vector<osg::Vec3f> checkpoints = {
        osg::Vec3f(400, 70, 12),
    };

    const osg::Vec3f start(56, 56, 12);
    const osg::Vec3f end(464, 464, 12);

    EXPECT_EQ(find(start, end, Flag_walk, 0.0f, checkpoints).mStatus, Status::Success);

    EXPECT_THAT(mPath,
        ElementsAre( //
            Vec3fEq(56.66664886474609375, 56.66664886474609375, 11.33333301544189453125),
            Vec3fEq(400, 70, 11.33333301544189453125),
            Vec3fEq(430.666656494140625, 113.33331298828125, 11.33333301544189453125),
            Vec3fEq(463.999969482421875, 463.999969482421875, 11.33333301544189453125)))
        << mPath;
}

TEST_F(DetourNavigatorNavigatorTest, find_path_should_skip_unreachable_checkpoints) {
    const std::array<float, 5 * 5> heightfieldData{ {
        0, 0, 0, 0, 0, // row 0
        0, 0, 0, 0, 0, // row 1
        0, 0, 1000, 0, 0, // row 2
        0, 0, 1000, 0, 0, // row 3
        0, 0, 0, 0, 0 // row 4
    } };
    const HeightfieldSurface surface = makeSquareHeightfieldSurface(heightfieldData);
    const std::int32_t cellSize = heightfieldTileSize * static_cast<std::int32_t>(surface.mSize - 1);

    ASSERT_TRUE(mNavigator->setWalker(mWalker, mAgentBounds));
    mNavigator->edit().addHeights(mCellPosition, cellSize, surface);
    update(*mNavigator, mPlayerPosition);
    mNavigator->awaitAll();

    const std::vector<osg::Vec3f> checkpoints = {
        osg::Vec3f(400, 70, 10000),
        osg::Vec3f(256, 256, 1000),
        osg::Vec3f(-1000, -1000, 0),
    };

    const osg::Vec3f start(56, 56, 12);
    const osg::Vec3f end(464, 464, 12);

    EXPECT_EQ(find(start, end, Flag_walk, 0.0f, checkpoints).mStatus, Status::Success);

    EXPECT_THAT(mPath,
        ElementsAre( //
            Vec3fEq(56.66664886474609375, 56.66664886474609375, 11.33333301544189453125),
            Vec3fEq(396.666656494140625, 79.33331298828125, 11.33333301544189453125),
            Vec3fEq(430.666656494140625, 113.33331298828125, 11.33333301544189453125),
            Vec3fEq(463.999969482421875, 463.999969482421875, 11.33333301544189453125)))
        << mPath;
}

struct DetourNavigatorNavigatorNotSupportedAgentBoundsTest : TestWithParam<AgentBounds> {};

TEST_P(DetourNavigatorNavigatorNotSupportedAgentBoundsTest, on_add_agent) {
    Threads::ThreadSystem threads(2);
    const Settings settings = makeSettings();
    Resource::CacheBudget budget(Resource::CacheBudget::sUnbounded);
    Vitals::Board board{ std::span<std::byte>() };
    Navigator navigator(threads, board, settings, nullptr, budget);
    EXPECT_FALSE(navigator.setWalker(ObjectId(std::size_t{ 1 }), GetParam()));
}

/// A walker wider than any tile's border has room for is taken, and paths at the widest that fits.
TEST_F(DetourNavigatorNavigatorTest, a_walker_however_wide_is_taken) {
    for (const CollisionShapeType shape :
        { CollisionShapeType::Aabb, CollisionShapeType::RotatingBox, CollisionShapeType::Cylinder }) {
        EXPECT_TRUE(
            mNavigator->setWalker(mWalker, { .mShapeType = shape, .mHalfExtents = osg::Vec3f(2890, 2890, 11.34f) })
        );
    }
}

const std::array notSupportedAgentBounds = {
    AgentBounds{ .mShapeType = CollisionShapeType::Aabb, .mHalfExtents = osg::Vec3f(0, 0, 0) },
    AgentBounds{ .mShapeType = CollisionShapeType::RotatingBox, .mHalfExtents = osg::Vec3f(0, 0, 0) },
    AgentBounds{ .mShapeType = CollisionShapeType::Cylinder, .mHalfExtents = osg::Vec3f(0, 0, 0) },
    AgentBounds{ .mShapeType = CollisionShapeType::Aabb, .mHalfExtents = osg::Vec3f(0, 0, 11.34f) },
    AgentBounds{ .mShapeType = CollisionShapeType::RotatingBox, .mHalfExtents = osg::Vec3f(0, 11.34f, 11.34f) },
    AgentBounds{ .mShapeType = CollisionShapeType::Cylinder, .mHalfExtents = osg::Vec3f(0, 0, 11.34f) },
    AgentBounds{ .mShapeType = CollisionShapeType::Aabb, .mHalfExtents = osg::Vec3f(1, 1, 0) },
    AgentBounds{ .mShapeType = CollisionShapeType::RotatingBox, .mHalfExtents = osg::Vec3f(1, 1, 0) },
    AgentBounds{ .mShapeType = CollisionShapeType::Cylinder, .mHalfExtents = osg::Vec3f(1, 1, 0) },
    AgentBounds{ .mShapeType = CollisionShapeType::Aabb, .mHalfExtents = osg::Vec3f(1, 1, 11.33f) },
    AgentBounds{ .mShapeType = CollisionShapeType::RotatingBox, .mHalfExtents = osg::Vec3f(1, 1, 11.33f) },
    AgentBounds{ .mShapeType = CollisionShapeType::Cylinder, .mHalfExtents = osg::Vec3f(1, 1, 11.33f) },
};

INSTANTIATE_TEST_SUITE_P(
    NotSupportedAgentBounds,
    DetourNavigatorNavigatorNotSupportedAgentBoundsTest,
    ValuesIn(notSupportedAgentBounds)
);

TEST_F(DetourNavigatorNavigatorTest, find_nearest_nav_mesh_position_should_return_nav_mesh_position) {
    const HeightfieldSurface surface = makeSquareHeightfieldSurface(defaultHeightfieldData);
    const std::int32_t cellSize = heightfieldTileSize * static_cast<std::int32_t>(surface.mSize - 1);

    ASSERT_TRUE(mNavigator->setWalker(mWalker, mAgentBounds));
    mNavigator->edit().addHeights(mCellPosition, cellSize, surface);
    update(*mNavigator, mPlayerPosition);
    awaitRequired(*mNavigator);

    const osg::Vec3f position(250, 250, 0);
    const osg::Vec3f searchAreaHalfExtents(1000, 1000, 1000);
    EXPECT_THAT(
        findNearestNavMeshPosition(*mNavigator, mAgentBounds, position, searchAreaHalfExtents, Flag_walk),
        Optional(Vec3fEq(250, 250, -71.0938))
    );
}

TEST_F(DetourNavigatorNavigatorTest, find_nearest_nav_mesh_position_should_return_nullopt_when_too_far) {
    const HeightfieldSurface surface = makeSquareHeightfieldSurface(defaultHeightfieldData);
    const std::int32_t cellSize = heightfieldTileSize * static_cast<std::int32_t>(surface.mSize - 1);

    ASSERT_TRUE(mNavigator->setWalker(mWalker, mAgentBounds));
    mNavigator->edit().addHeights(mCellPosition, cellSize, surface);
    update(*mNavigator, mPlayerPosition);
    awaitRequired(*mNavigator);

    const osg::Vec3f position(250, 250, 250);
    const osg::Vec3f searchAreaHalfExtents(100, 100, 100);
    EXPECT_EQ(
        findNearestNavMeshPosition(*mNavigator, mAgentBounds, position, searchAreaHalfExtents, Flag_walk), std::nullopt
    );
}

TEST_F(DetourNavigatorNavigatorTest, find_nearest_nav_mesh_position_should_return_nullopt_when_flags_do_not_match) {
    const HeightfieldSurface surface = makeSquareHeightfieldSurface(defaultHeightfieldData);
    const std::int32_t cellSize = heightfieldTileSize * static_cast<std::int32_t>(surface.mSize - 1);

    ASSERT_TRUE(mNavigator->setWalker(mWalker, mAgentBounds));
    mNavigator->edit().addHeights(mCellPosition, cellSize, surface);
    update(*mNavigator, mPlayerPosition);
    awaitRequired(*mNavigator);

    const osg::Vec3f position(250, 250, 0);
    const osg::Vec3f searchAreaHalfExtents(1000, 1000, 1000);
    EXPECT_EQ(
        findNearestNavMeshPosition(*mNavigator, mAgentBounds, position, searchAreaHalfExtents, Flag_swim), std::nullopt
    );
}

TEST_F(DetourNavigatorNavigatorTest, should_not_post_jobs_for_tiles_outside_processing_range) {
    btBoxShape box(btVector3(20, 20, 100));
    const auto compound = std::make_shared<btCompoundShape>();
    compound->addChildShape(btTransform(btMatrix3x3::getIdentity(), btVector3(0, 0, 0)), &box);

    const btTransform transform{ btMatrix3x3::getIdentity(), btVector3(100512, 256, 0) };

    ASSERT_TRUE(mNavigator->setWalker(mWalker, mAgentBounds));
    mNavigator->edit().add(ObjectId(compound.get()), { .mGround = compound }, transform, ObjectPlacement::Placed);
    update(*mNavigator, mPlayerPosition);
    mNavigator->awaitAll();

    EXPECT_EQ(mNavigator->getStats().mSchedule.mTaken, 0);
}

TEST_F(DetourNavigatorNavigatorTest, should_add_jobs_for_tiles_when_they_get_in_range) {
    btBoxShape box(btVector3(20, 20, 100));
    const auto compound = std::make_shared<btCompoundShape>();
    compound->addChildShape(btTransform(btMatrix3x3::getIdentity(), btVector3(0, 0, 0)), &box);

    const btTransform transform{ btMatrix3x3::getIdentity(), btVector3(100512, 256, 0) };

    ASSERT_TRUE(mNavigator->setWalker(mWalker, mAgentBounds));
    mNavigator->edit().add(ObjectId(compound.get()), { .mGround = compound }, transform, ObjectPlacement::Placed);
    update(*mNavigator, mPlayerPosition);
    mNavigator->awaitAll();

    EXPECT_EQ(mNavigator->getStats().mSchedule.mTaken, 0);

    update(*mNavigator, osg::Vec3f(100512, 256, 0));
    mNavigator->awaitAll();

    EXPECT_EQ(mNavigator->getStats().mSchedule.mTaken, 1);
}

TEST_F(DetourNavigatorNavigatorTest, should_handle_lifted_heightfield) {
    constexpr std::array<float, 5 * 5> heightfieldData{ {
        1000, 1000, 1000, 1000, 1000, // row 0
        1000, 1025, 1025, 1025, 1025, // row 1
        1000, 1025, 1100, 1100, 1100, // row 2
        1000, 1025, 1100, 1100, 1100, // row 3
        1000, 1025, 1100, 1100, 1100 // row 4
    } };

    const HeightfieldSurface surface = makeSquareHeightfieldSurface(heightfieldData);
    const std::int32_t cellSize = heightfieldTileSize * static_cast<std::int32_t>(surface.mSize - 1);

    ASSERT_TRUE(mNavigator->setWalker(mWalker, mAgentBounds));
    mNavigator->edit().addHeights(mCellPosition, cellSize, surface);
    update(*mNavigator, mPlayerPosition);
    awaitRequired(*mNavigator);

    const osg::Vec3f start{ 52, 460, 1001 };
    const osg::Vec3f end{ 460, 52, 1001 };

    EXPECT_EQ(find(start, end, Flag_walk).mStatus, Status::Success);

    EXPECT_THAT(mPath,
        ElementsAre( //
            Vec3fEq(56.66664886474609375, 460, 1019.9999),
            Vec3fEq(460, 56.66664886474609375, 1019.9999)))
        << mPath;
}

struct DetourNavigatorUpdateTest : TestWithParam<std::function<void(Navigator&)>> {};

TEST_P(DetourNavigatorUpdateTest, update_should_change_covered_area_when_player_moves) {
    Threads::ThreadSystem threads(2);
    Settings settings = makeSettings();
    settings.mMaxTilesNumber = 5;
    Resource::CacheBudget budget(Resource::CacheBudget::sUnbounded);
    Vitals::Board board{ std::span<std::byte>() };
    Navigator navigator(threads, board, settings, nullptr, budget);
    const AgentBounds agentBounds{ .mShapeType = CollisionShapeType::Aabb, .mHalfExtents = { 29, 29, 66 } };
    ASSERT_TRUE(navigator.setWalker(ObjectId(&agentBounds), agentBounds));

    GetParam()(navigator);

    update(navigator, osg::Vec3f(3000, 3000, 0));
    navigator.awaitAll();

    {
        const auto navMesh = navigator.getNavMesh(agentBounds);
        ASSERT_NE(navMesh, nullptr);

        const TilePosition expectedTiles[] = { { 3, 4 }, { 4, 3 }, { 4, 4 }, { 4, 5 }, { 5, 4 } };
        const auto usedTiles = getUsedTiles(*navMesh);
        EXPECT_THAT(usedTiles, UnorderedElementsAreArray(expectedTiles)) << usedTiles;
    }

    update(navigator, osg::Vec3f(4000, 3000, 0));
    navigator.awaitAll();

    {
        const auto navMesh = navigator.getNavMesh(agentBounds);
        ASSERT_NE(navMesh, nullptr);

        const TilePosition expectedTiles[] = { { 4, 4 }, { 5, 3 }, { 5, 4 }, { 5, 5 }, { 6, 4 } };
        const auto usedTiles = getUsedTiles(*navMesh);
        EXPECT_THAT(usedTiles, UnorderedElementsAreArray(expectedTiles)) << usedTiles;
    }
}

TEST_P(DetourNavigatorUpdateTest, update_should_change_covered_area_when_player_moves_without_waiting_for_all) {
    Threads::ThreadSystem threads(2);
    Settings settings = makeSettings();
    settings.mMaxTilesNumber = 1;
    settings.mWaitUntilMinDistanceToPlayer = 1;
    Resource::CacheBudget budget(Resource::CacheBudget::sUnbounded);
    Vitals::Board board{ std::span<std::byte>() };
    Navigator navigator(threads, board, settings, nullptr, budget);
    const AgentBounds agentBounds{ .mShapeType = CollisionShapeType::Aabb, .mHalfExtents = { 29, 29, 66 } };
    ASSERT_TRUE(navigator.setWalker(ObjectId(&agentBounds), agentBounds));

    GetParam()(navigator);

    update(navigator, osg::Vec3f(3000, 3000, 0));
    awaitRequired(navigator);

    {
        const auto navMesh = navigator.getNavMesh(agentBounds);
        ASSERT_NE(navMesh, nullptr);

        const TilePosition expectedTile(4, 4);
        const auto usedTiles = getUsedTiles(*navMesh);
        EXPECT_THAT(usedTiles, Contains(expectedTile)) << usedTiles;
    }

    update(navigator, osg::Vec3f(6000, 3000, 0));
    awaitRequired(navigator);

    {
        const auto navMesh = navigator.getNavMesh(agentBounds);
        ASSERT_NE(navMesh, nullptr);

        const TilePosition expectedTile(8, 4);
        const auto usedTiles = getUsedTiles(*navMesh);
        EXPECT_THAT(usedTiles, Contains(expectedTile)) << usedTiles;
    }
}

TEST_P(DetourNavigatorUpdateTest, update_should_change_covered_area_when_player_moves_with_db) {
    Threads::ThreadSystem threads(2);
    Disk::FileSystem disk;
    Settings settings = makeSettings();
    settings.mMaxTilesNumber = 1;
    settings.mWaitUntilMinDistanceToPlayer = 1;
    Resource::CacheBudget budget(Resource::CacheBudget::sUnbounded);
    TileStore store(threads, disk, TestingOpenMW::currentTestDirPath() / "navmesh");
    Vitals::Board board{ std::span<std::byte>() };
    Navigator navigator(threads, board, settings, &store, budget);
    const AgentBounds agentBounds{ .mShapeType = CollisionShapeType::Aabb, .mHalfExtents = { 29, 29, 66 } };
    ASSERT_TRUE(navigator.setWalker(ObjectId(&agentBounds), agentBounds));

    GetParam()(navigator);

    update(navigator, osg::Vec3f(3000, 3000, 0));
    awaitRequired(navigator);

    {
        const auto navMesh = navigator.getNavMesh(agentBounds);
        ASSERT_NE(navMesh, nullptr);

        const TilePosition expectedTile(4, 4);
        const auto usedTiles = getUsedTiles(*navMesh);
        EXPECT_THAT(usedTiles, Contains(expectedTile)) << usedTiles;
    }

    update(navigator, osg::Vec3f(6000, 3000, 0));
    awaitRequired(navigator);

    {
        const auto navMesh = navigator.getNavMesh(agentBounds);
        ASSERT_NE(navMesh, nullptr);

        const TilePosition expectedTile(8, 4);
        const auto usedTiles = getUsedTiles(*navMesh);
        EXPECT_THAT(usedTiles, Contains(expectedTile)) << usedTiles;
    }
}

struct AddHeightfieldSurface {
    static constexpr std::size_t sSize = 65;
    static constexpr float sHeights[sSize * sSize]{};

    void operator()(Navigator& navigator) const {
        const osg::Vec2i cellPosition(0, 0);
        const HeightfieldSurface surface{
            .mHeights = sHeights,
            .mSize = sSize,
        };
        const std::int32_t cellSize = heightfieldTileSize * static_cast<std::int32_t>(surface.mSize - 1);
        navigator.edit().addHeights(cellPosition, cellSize, surface);
    }
};

struct AddHeightfieldPlane {
    void operator()(Navigator& navigator) const {
        const osg::Vec2i cellPosition(0, 0);
        const HeightfieldPlane plane{ .mHeight = 0 };
        const std::int32_t cellSize = 8192;
        navigator.edit().addHeights(cellPosition, cellSize, plane);
    }
};

struct AddWater {
    void operator()(Navigator& navigator) const {
        const osg::Vec2i cellPosition(0, 0);
        const float level = 0;
        const std::int32_t cellSize = 8192;
        navigator.edit().addWater(cellPosition, cellSize, level);
    }
};

struct AddObject {
    const float mSize = 8192;
    std::shared_ptr<const btBoxShape> mBox = std::make_shared<btBoxShape>(btVector3(mSize, mSize, 1));

    void operator()(Navigator& navigator) const {
        navigator.edit().add(
            ObjectId(mBox.get()), { .mGround = mBox }, btTransform::getIdentity(), ObjectPlacement::Placed
        );
    }
};

struct AddAll {
    AddHeightfieldSurface mAddHeightfieldSurface;
    AddHeightfieldPlane mAddHeightfieldPlane;
    AddWater mAddWater;
    AddObject mAddObject;

    void operator()(Navigator& navigator) const {
        mAddHeightfieldSurface(navigator);
        mAddHeightfieldPlane(navigator);
        mAddWater(navigator);
        mAddObject(navigator);
    }
};

const std::function<void(Navigator&)> addNavMeshData[] = {
    AddHeightfieldSurface{},
    AddHeightfieldPlane{},
    AddWater{},
    AddObject{},
    AddAll{},
};

INSTANTIATE_TEST_SUITE_P(DifferentNavMeshData, DetourNavigatorUpdateTest, ValuesIn(addNavMeshData));
} // namespace
