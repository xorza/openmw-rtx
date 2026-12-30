#include <array>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <limits>
#include <memory>
#include <mutex>
#include <span>
#include <thread>

#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <BulletCollision/CollisionShapes/btBoxShape.h>
#include <BulletCollision/CollisionShapes/btCompoundShape.h>
#include <BulletCollision/CollisionShapes/btHeightfieldTerrainShape.h>
#include <osg/io_utils> // IWYU pragma: keep: the vectors' operator<<, which a test's message calls

#include <components/bullethelpers/heightfield.hpp>
#include <components/detournavigator/navigatorimpl.hpp>
#include <components/detournavigator/navigatorutils.hpp>
#include <components/detournavigator/navmeshtilestore.hpp>
#include <components/esm3/loadcell.hpp>
#include <components/esm3/loadland.hpp>
#include <components/esm3/loadpgrd.hpp>
#include <components/loadinglistener/loadinglistener.hpp>
#include <components/misc/rng.hpp>
#include <components/resource/bulletshape.hpp>
#include <components/resource/cachebudget.hpp>
#include <components/testing/util.hpp>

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
using namespace DetourNavigator;
using namespace DetourNavigator::Tests;

constexpr std::int32_t heightfieldTileSize = ESM::Land::REAL_SIZE / (ESM::Land::LAND_SIZE - 1);

struct DetourNavigatorNavigatorTest : Test {
    Settings mSettings = makeSettings();
    Resource::CacheBudget mBudget{ Resource::CacheBudget::sUnbounded };
    std::unique_ptr<Navigator> mNavigator = std::make_unique<NavigatorImpl>(
        mSettings,
        std::make_unique<NavMeshTileStore>(TestingOpenMW::currentTestDirPath() / "navmesh"),
        mBudget
    );
    const osg::Vec3f mPlayerPosition{ 256, 256, 0 };
    const ESM::RefId mWorldspace = ESM::RefId::stringRefId("sys::default");
    const AgentBounds mAgentBounds{ .mShapeType = CollisionShapeType::Aabb, .mHalfExtents = { 29, 29, 66 } };
    osg::Vec3f mStart{ 52, 460, 1 };
    osg::Vec3f mEnd{ 460, 52, 1 };
    std::deque<osg::Vec3f> mPath;
    std::back_insert_iterator<std::deque<osg::Vec3f>> mOut{ mPath };
    AreaCosts mAreaCosts;
    Loading::Listener mListener;
    const osg::Vec2i mCellPosition{ 0, 0 };
    const float mEndTolerance = 0;
    const btTransform mTransform{ btMatrix3x3::getIdentity(), btVector3(256, 256, 0) };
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

template <class T, std::size_t size>
std::pair<T, T> getMinMaxHeight(const std::array<T, size>& values) {
    const auto [min, max] = std::minmax_element(values.begin(), values.end());
    if (*min == *max) {
        return { *min, *min + 1 };
    }
    return { *min, *max };
}

template <std::size_t size>
std::unique_ptr<btHeightfieldTerrainShape> makeSquareHeightfieldTerrainShape(
    const std::array<btScalar, size>& values,
    btScalar heightScale = 1,
    std::int32_t upAxis = 2,
    PHY_ScalarType heightDataType = PHY_FLOAT,
    bool flipQuadEdges = false
) {
    const auto width = static_cast<std::int32_t>(std::sqrt(size));
    const auto [minHeight, maxHeight] = getMinMaxHeight(values);
    return std::make_unique<btHeightfieldTerrainShape>(
        width, width, values.data(), heightScale, minHeight, maxHeight, upAxis, heightDataType, flipQuadEdges
    );
}

template <std::size_t size>
HeightfieldSurface makeSquareHeightfieldSurface(const std::array<float, size>& values) {
    const auto [minHeight, maxHeight] = getMinMaxHeight(values);
    return HeightfieldSurface{
        .mHeights = values.data(),
        .mSize = static_cast<std::size_t>(std::sqrt(size)),
        .mMinHeight = minHeight,
        .mMaxHeight = maxHeight,
    };
}

template <class T>
std::shared_ptr<const Resource::BulletShapeInstance> makeBulletShapeInstance(std::unique_ptr<T>&& shape) {
    auto bulletShape = std::make_shared<Resource::BulletShape>();
    bulletShape->mCollisionShape.reset(std::move(shape).release());
    return std::make_shared<Resource::BulletShapeInstance>(bulletShape);
}

template <class T>
class CollisionShapeInstance {
public:
    explicit CollisionShapeInstance(std::unique_ptr<T>&& shape)
        : mInstance(makeBulletShapeInstance(std::move(shape))) {}

    T& shape() const { return static_cast<T&>(*mInstance->mCollisionShape); }

    const std::shared_ptr<const Resource::BulletShapeInstance>& instance() const { return mInstance; }

private:
    std::shared_ptr<const Resource::BulletShapeInstance> mInstance;
};

btVector3 getHeightfieldShift(const osg::Vec2i& cellPosition, std::int32_t cellSize, float minHeight, float maxHeight) {
    return BulletHelpers::getHeightfieldShift(cellPosition.x(), cellPosition.x(), cellSize, minHeight, maxHeight);
}

TEST_F(DetourNavigatorNavigatorTest, find_path_for_empty_should_return_empty) {
    EXPECT_EQ(
        findPath(*mNavigator, mAgentBounds, mStart, mEnd, Flag_walk, mAreaCosts, mEndTolerance, {}, mOut).mStatus,
        Status::NavMeshNotFound
    );
    EXPECT_EQ(mPath, std::deque<osg::Vec3f>());
}

TEST_F(DetourNavigatorNavigatorTest, find_path_for_existing_agent_with_no_navmesh_should_throw_exception) {
    ASSERT_TRUE(mNavigator->addAgent(mAgentBounds));
    EXPECT_EQ(
        findPath(*mNavigator, mAgentBounds, mStart, mEnd, Flag_walk, mAreaCosts, mEndTolerance, {}, mOut).mStatus,
        Status::StartPolygonNotFound
    );
}

TEST_F(DetourNavigatorNavigatorTest, add_agent_should_count_each_agent) {
    ASSERT_TRUE(mNavigator->addAgent(mAgentBounds));
    ASSERT_TRUE(mNavigator->addAgent(mAgentBounds));
    mNavigator->removeAgent(mAgentBounds);
    EXPECT_EQ(
        findPath(*mNavigator, mAgentBounds, mStart, mEnd, Flag_walk, mAreaCosts, mEndTolerance, {}, mOut).mStatus,
        Status::StartPolygonNotFound
    );
}

TEST_F(DetourNavigatorNavigatorTest, update_then_find_path_should_return_path) {
    const HeightfieldSurface surface = makeSquareHeightfieldSurface(defaultHeightfieldData);
    const std::int32_t cellSize = heightfieldTileSize * static_cast<std::int32_t>(surface.mSize - 1);

    ASSERT_TRUE(mNavigator->addAgent(mAgentBounds));
    auto updateGuard = mNavigator->makeUpdateGuard();
    mNavigator->addHeightfield(mCellPosition, cellSize, surface, updateGuard.get());
    mNavigator->update(mPlayerPosition, updateGuard.get());
    updateGuard.reset();
    mNavigator->wait(WaitConditionType::requiredTilesPresent, &mListener);

    EXPECT_EQ(
        findPath(*mNavigator, mAgentBounds, mStart, mEnd, Flag_walk, mAreaCosts, mEndTolerance, {}, mOut).mStatus,
        Status::Success
    );

    EXPECT_THAT(mPath,
        ElementsAre( //
            Vec3fEq(56.66664886474609375, 460, 1.99999392032623291015625),
            Vec3fEq(460, 56.66664886474609375, 1.99999392032623291015625)))
        << mPath;
}

/// A path says it goes over the pathgrid where one of its links is a part of it: over two floors, 300 across and 200
/// apart, that a link alone joins. In the leg to a checkpoint as in the last.
TEST_F(DetourNavigatorNavigatorTest, find_path_should_say_whether_it_goes_over_the_pathgrid) {
    const CollisionShapeInstance here(std::make_unique<btBoxShape>(btVector3(150, 150, 100)));
    const CollisionShapeInstance there(std::make_unique<btBoxShape>(btVector3(150, 150, 100)));
    const auto at = [](const float x) { return btTransform(btMatrix3x3::getIdentity(), btVector3(x, 250, -100)); };
    ESM::Pathgrid pathgrid;
    pathgrid.mPoints = { { 200, 250, 0 }, { 600, 250, 0 } };
    pathgrid.mEdges = { { .mV0 = 0, .mV1 = 1 }, { .mV0 = 1, .mV1 = 0 } };

    ASSERT_TRUE(mNavigator->addAgent(mAgentBounds));
    mNavigator->addObject(
        ObjectId(&here.shape()), ObjectShapes(here.instance()), at(150), ObjectPlacement::Placed, nullptr
    );
    mNavigator->addObject(
        ObjectId(&there.shape()), ObjectShapes(there.instance()), at(650), ObjectPlacement::Placed, nullptr
    );
    mNavigator->addPathgrid(ESM::Cell(), pathgrid);
    mNavigator->update(mPlayerPosition, nullptr);
    mNavigator->wait(WaitConditionType::allJobsDone, &mListener);

    const osg::Vec3f start(100, 250, 0);
    const osg::Vec3f sameFloor(200, 200, 0);
    const osg::Vec3f otherFloor[] = { { 650, 250, 0 } };
    const auto find = [&](Flags flags, const osg::Vec3f& end, std::span<const osg::Vec3f> checkpoints) {
        return findPath(*mNavigator, mAgentBounds, start, end, flags, mAreaCosts, mEndTolerance, checkpoints, mOut);
    };

    const struct {
        const char* mName = nullptr;
        FoundPath mFound;
        Status mStatus = Status::Success;
        bool mOverPathgrid = false;
    } cases[] = {
        { "the link alone leads there", find(Flag_walk | Flag_usePathgrid, otherFloor[0], {}), Status::Success, true },
        { "links are barred", find(Flag_walk, otherFloor[0], {}), Status::PartialPath, false },
        { "the ground leads there", find(Flag_walk | Flag_usePathgrid, sameFloor, {}), Status::Success, false },
        { "over and back for a checkpoint", find(Flag_walk | Flag_usePathgrid, sameFloor, otherFloor), Status::Success,
            true },
        { "over in the leg to a checkpoint alone",
            find(Flag_walk | Flag_usePathgrid, osg::Vec3f(700, 200, 0), otherFloor), Status::Success, true },
    };

    for (const auto& [name, found, status, overPathgrid] : cases) {
        EXPECT_EQ(found.mStatus, status) << name;
        EXPECT_EQ(found.mOverPathgrid, overPathgrid) << name;
    }
}

TEST_F(DetourNavigatorNavigatorTest, find_path_to_the_start_position_should_contain_single_point) {
    const HeightfieldSurface surface = makeSquareHeightfieldSurface(defaultHeightfieldData);
    const std::int32_t cellSize = heightfieldTileSize * static_cast<std::int32_t>(surface.mSize - 1);

    ASSERT_TRUE(mNavigator->addAgent(mAgentBounds));
    auto updateGuard = mNavigator->makeUpdateGuard();
    mNavigator->addHeightfield(mCellPosition, cellSize, surface, updateGuard.get());
    mNavigator->update(mPlayerPosition, updateGuard.get());
    updateGuard.reset();
    mNavigator->wait(WaitConditionType::requiredTilesPresent, &mListener);

    EXPECT_EQ(
        findPath(*mNavigator, mAgentBounds, mStart, mStart, Flag_walk, mAreaCosts, mEndTolerance, {}, mOut).mStatus,
        Status::Success
    );

    EXPECT_THAT(mPath, ElementsAre(Vec3fEq(56.66666412353515625, 460, 1.99998295307159423828125))) << mPath;
}

TEST_F(DetourNavigatorNavigatorTest, add_object_should_change_navmesh) {
    mSettings.mWaitUntilMinDistanceToPlayer = 0;
    mNavigator = std::make_unique<NavigatorImpl>(
        mSettings, std::make_unique<NavMeshTileStore>(TestingOpenMW::currentTestDirPath() / "navmesh"), mBudget
    );

    const HeightfieldSurface surface = makeSquareHeightfieldSurface(defaultHeightfieldData);
    const std::int32_t cellSize = heightfieldTileSize * static_cast<std::int32_t>(surface.mSize - 1);

    CollisionShapeInstance compound(std::make_unique<btCompoundShape>());
    compound.shape().addChildShape(
        btTransform(btMatrix3x3::getIdentity(), btVector3(0, 0, 0)), new btBoxShape(btVector3(20, 20, 100))
    );

    ASSERT_TRUE(mNavigator->addAgent(mAgentBounds));
    mNavigator->addHeightfield(mCellPosition, cellSize, surface, nullptr);
    mNavigator->update(mPlayerPosition, nullptr);
    mNavigator->wait(WaitConditionType::allJobsDone, &mListener);

    EXPECT_EQ(
        findPath(*mNavigator, mAgentBounds, mStart, mEnd, Flag_walk, mAreaCosts, mEndTolerance, {}, mOut).mStatus,
        Status::Success
    );

    EXPECT_THAT(mPath,
        ElementsAre( //
            Vec3fEq(56.66666412353515625, 460, 1.99998295307159423828125),
            Vec3fEq(460, 56.66666412353515625, 1.99998295307159423828125)))
        << mPath;

    {
        auto updateGuard = mNavigator->makeUpdateGuard();
        mNavigator->addObject(
            ObjectId(&compound.shape()), ObjectShapes(compound.instance()), mTransform, ObjectPlacement::Placed,
            updateGuard.get()
        );
        mNavigator->update(mPlayerPosition, updateGuard.get());
    }
    mNavigator->wait(WaitConditionType::allJobsDone, &mListener);

    mPath.clear();
    mOut = std::back_inserter(mPath);
    EXPECT_EQ(
        findPath(*mNavigator, mAgentBounds, mStart, mEnd, Flag_walk, mAreaCosts, mEndTolerance, {}, mOut).mStatus,
        Status::Success
    );

    EXPECT_THAT(mPath,
        ElementsAre( //
            Vec3fEq(56.66664886474609375, 460, 1.99999392032623291015625),
            Vec3fEq(181.33331298828125, 215.33331298828125, -20.6666717529296875),
            Vec3fEq(215.33331298828125, 181.33331298828125, -20.6666717529296875),
            Vec3fEq(460, 56.66664886474609375, 1.99999392032623291015625)))
        << mPath;
}

/// A box, a door and a second box, each in a tile of its own a tile from the next. The first two are handed over
/// as moved, one by each way in, and the third as placed: the meshes of the first two tiles hold what moved and
/// the third's does not.
TEST_F(DetourNavigatorNavigatorTest, a_mesh_holds_what_was_added_moved) {
    const float tile = getTileSize(mSettings.mRecast) / mSettings.mRecast.mRecastScaleFactor;
    const auto at = [&](const float tiles) {
        return btTransform(btMatrix3x3::getIdentity(), btVector3(tile * tiles, tile / 2, 0));
    };
    const CollisionShapeInstance box(std::make_unique<btBoxShape>(btVector3(20, 20, 100)));
    const CollisionShapeInstance door(std::make_unique<btBoxShape>(btVector3(20, 20, 100)));
    const CollisionShapeInstance standing(std::make_unique<btBoxShape>(btVector3(20, 20, 100)));

    ASSERT_TRUE(mNavigator->addAgent(mAgentBounds));
    mNavigator->addObject(
        ObjectId(&box.shape()), ObjectShapes(box.instance()), at(0.5f), ObjectPlacement::Moved, nullptr
    );
    mNavigator->addObject(
        ObjectId(&door.shape()),
        DoorShapes(door.instance(), osg::Vec3f(tile * 2.5f, 0, 0), osg::Vec3f(tile * 2.5f, tile, 0)), at(2.5f),
        ObjectPlacement::Moved, nullptr
    );
    mNavigator->addObject(
        ObjectId(&standing.shape()), ObjectShapes(standing.instance()), at(4.5f), ObjectPlacement::Placed, nullptr
    );
    mNavigator->update(mPlayerPosition, nullptr);
    mNavigator->wait(WaitConditionType::allJobsDone, &mListener);

    const RecastMeshTiles tiles = mNavigator->getRecastMeshTiles();
    const auto holdsMoved = [&](const TilePosition& tilePosition) {
        const auto found = tiles.find(tilePosition);
        EXPECT_NE(found, tiles.end()) << tilePosition;
        return found != tiles.end() && found->second->holdsMoved();
    };
    EXPECT_TRUE(holdsMoved(TilePosition(0, 0)));
    EXPECT_TRUE(holdsMoved(TilePosition(2, 0)));
    EXPECT_FALSE(holdsMoved(TilePosition(4, 0)));
}

TEST_F(DetourNavigatorNavigatorTest, update_changed_object_should_change_navmesh) {
    const HeightfieldSurface surface = makeSquareHeightfieldSurface(defaultHeightfieldData);
    const std::int32_t cellSize = heightfieldTileSize * static_cast<std::int32_t>(surface.mSize - 1);

    CollisionShapeInstance compound(std::make_unique<btCompoundShape>());
    compound.shape().addChildShape(
        btTransform(btMatrix3x3::getIdentity(), btVector3(0, 0, 0)), new btBoxShape(btVector3(20, 20, 100))
    );

    ASSERT_TRUE(mNavigator->addAgent(mAgentBounds));
    mNavigator->addHeightfield(mCellPosition, cellSize, surface, nullptr);
    mNavigator->addObject(
        ObjectId(&compound.shape()), ObjectShapes(compound.instance()), mTransform, ObjectPlacement::Placed, nullptr
    );
    mNavigator->update(mPlayerPosition, nullptr);
    mNavigator->wait(WaitConditionType::allJobsDone, &mListener);

    EXPECT_EQ(
        findPath(*mNavigator, mAgentBounds, mStart, mEnd, Flag_walk, mAreaCosts, mEndTolerance, {}, mOut).mStatus,
        Status::Success
    );

    EXPECT_THAT(mPath,
        ElementsAre( //
            Vec3fEq(56.66664886474609375, 460, 1.99999392032623291015625),
            Vec3fEq(181.33331298828125, 215.33331298828125, -20.6666717529296875),
            Vec3fEq(215.33331298828125, 181.33331298828125, -20.6666717529296875),
            Vec3fEq(460, 56.66664886474609375, 1.99999392032623291015625)))
        << mPath;

    compound.shape().updateChildTransform(0, btTransform(btMatrix3x3::getIdentity(), btVector3(1000, 0, 0)));

    mNavigator->updateObject(ObjectId(&compound.shape()), ObjectShapes(compound.instance()), mTransform, nullptr);
    // The step that sees the telling, a step of a paused world, and one that ends a nanosecond of the world's
    // time short of the rest time: the mesh stands as it was built.
    mNavigator->settle(std::chrono::nanoseconds::zero(), nullptr);
    mNavigator->settle(std::chrono::nanoseconds::zero(), nullptr);
    mNavigator->settle(mSettings.mMinUpdateInterval - std::chrono::nanoseconds(1), nullptr);
    mNavigator->update(mPlayerPosition, nullptr);
    mNavigator->wait(WaitConditionType::allJobsDone, &mListener);

    mPath.clear();
    mOut = std::back_inserter(mPath);
    EXPECT_EQ(
        findPath(*mNavigator, mAgentBounds, mStart, mEnd, Flag_walk, mAreaCosts, mEndTolerance, {}, mOut).mStatus,
        Status::Success
    );

    EXPECT_THAT(mPath,
        ElementsAre( //
            Vec3fEq(56.66664886474609375, 460, 1.99999392032623291015625),
            Vec3fEq(181.33331298828125, 215.33331298828125, -20.6666717529296875),
            Vec3fEq(215.33331298828125, 181.33331298828125, -20.6666717529296875),
            Vec3fEq(460, 56.66664886474609375, 1.99999392032623291015625)))
        << mPath;

    mNavigator->settle(std::chrono::nanoseconds(1), nullptr);
    mNavigator->update(mPlayerPosition, nullptr);
    mNavigator->wait(WaitConditionType::allJobsDone, &mListener);

    mPath.clear();
    mOut = std::back_inserter(mPath);
    EXPECT_EQ(
        findPath(*mNavigator, mAgentBounds, mStart, mEnd, Flag_walk, mAreaCosts, mEndTolerance, {}, mOut).mStatus,
        Status::Success
    );

    EXPECT_THAT(mPath,
        ElementsAre( //
            Vec3fEq(56.66664886474609375, 460, 1.99999392032623291015625),
            Vec3fEq(460, 56.66664886474609375, 1.99999392032623291015625)))
        << mPath;
}

TEST_F(DetourNavigatorNavigatorTest, for_overlapping_heightfields_objects_should_use_higher) {
    CollisionShapeInstance heightfield1(makeSquareHeightfieldTerrainShape(defaultHeightfieldDataScalar));
    heightfield1.shape().setLocalScaling(btVector3(128, 128, 1));

    const std::array<btScalar, 5 * 5> heightfieldData2{ {
        -25, -25, -25, -25, -25, // row 0
        -25, -25, -25, -25, -25, // row 1
        -25, -25, -25, -25, -25, // row 2
        -25, -25, -25, -25, -25, // row 3
        -25, -25, -25, -25, -25 // row 4
    } };
    CollisionShapeInstance heightfield2(makeSquareHeightfieldTerrainShape(heightfieldData2));
    heightfield2.shape().setLocalScaling(btVector3(128, 128, 1));

    const btTransform transform{ btMatrix3x3::getIdentity(), btVector3(256, 256, -50) };

    ASSERT_TRUE(mNavigator->addAgent(mAgentBounds));
    mNavigator->addObject(
        ObjectId(&heightfield1.shape()), ObjectShapes(heightfield1.instance()), transform, ObjectPlacement::Placed,
        nullptr
    );
    mNavigator->addObject(
        ObjectId(&heightfield2.shape()), ObjectShapes(heightfield2.instance()), transform, ObjectPlacement::Placed,
        nullptr
    );
    mNavigator->update(mPlayerPosition, nullptr);
    mNavigator->wait(WaitConditionType::allJobsDone, &mListener);

    EXPECT_EQ(
        findPath(*mNavigator, mAgentBounds, mStart, mEnd, Flag_walk, mAreaCosts, mEndTolerance, {}, mOut).mStatus,
        Status::Success
    );

    EXPECT_THAT(mPath,
        ElementsAre( //
            Vec3fEq(56.66664886474609375, 460, 1.99999392032623291015625),
            Vec3fEq(460, 56.66664886474609375, 1.99999392032623291015625)))
        << mPath;
}

TEST_F(DetourNavigatorNavigatorTest, only_one_heightfield_per_cell_is_allowed) {
    const HeightfieldSurface surface1 = makeSquareHeightfieldSurface(defaultHeightfieldData);
    const std::int32_t cellSize1 = heightfieldTileSize * static_cast<std::int32_t>(surface1.mSize - 1);

    const std::array<float, 5 * 5> heightfieldData2{ {
        -25, -25, -25, -25, -25, // row 0
        -25, -25, -25, -25, -25, // row 1
        -25, -25, -25, -25, -25, // row 2
        -25, -25, -25, -25, -25, // row 3
        -25, -25, -25, -25, -25 // row 4
    } };
    const HeightfieldSurface surface2 = makeSquareHeightfieldSurface(heightfieldData2);
    const std::int32_t cellSize2 = heightfieldTileSize * static_cast<std::int32_t>(surface2.mSize - 1);

    ASSERT_TRUE(mNavigator->addAgent(mAgentBounds));
    mNavigator->addHeightfield(mCellPosition, cellSize1, surface1, nullptr);
    mNavigator->update(mPlayerPosition, nullptr);
    mNavigator->wait(WaitConditionType::allJobsDone, &mListener);

    const Version version = mNavigator->getNavMesh(mAgentBounds)->lockConst()->getVersion();

    mNavigator->addHeightfield(mCellPosition, cellSize2, surface2, nullptr);
    mNavigator->update(mPlayerPosition, nullptr);
    mNavigator->wait(WaitConditionType::allJobsDone, &mListener);

    EXPECT_EQ(mNavigator->getNavMesh(mAgentBounds)->lockConst()->getVersion(), version);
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
std::shared_ptr<const Resource::BulletShapeInstance> makeAvoidedGround() {
    auto bulletShape = std::make_shared<Resource::BulletShape>();
    auto ground = makeSquareHeightfieldTerrainShape(defaultHeightfieldDataScalar);
    ground->setLocalScaling(btVector3(128, 128, 1));
    bulletShape->mCollisionShape.reset(ground.release());
    auto avoided = makeSquareHeightfieldTerrainShape(avoidedHeights);
    avoided->setLocalScaling(btVector3(128, 128, 1));
    bulletShape->mAvoidCollisionShape.reset(avoided.release());
    return std::make_shared<const Resource::BulletShapeInstance>(bulletShape);
}

TEST_F(DetourNavigatorNavigatorTest, path_should_be_around_avoid_shape) {
    const auto instance = makeAvoidedGround();

    ASSERT_TRUE(mNavigator->addAgent(mAgentBounds));
    mNavigator->addObject(
        ObjectId(instance->mCollisionShape.get()), ObjectShapes(instance), mTransform, ObjectPlacement::Placed, nullptr
    );
    mNavigator->update(mPlayerPosition, nullptr);
    mNavigator->wait(WaitConditionType::allJobsDone, &mListener);

    EXPECT_EQ(
        findPath(*mNavigator, mAgentBounds, mStart, mEnd, Flag_walk, mAreaCosts, mEndTolerance, {}, mOut).mStatus,
        Status::Success
    );

    EXPECT_THAT(mPath,
        ElementsAre( //
            Vec3fEq(56.66664886474609375, 460, 51.999996185302734375),
            Vec3fEq(192.666656494140625, 249.3332977294921875, 6.666663646697998046875),
            Vec3fEq(249.3332977294921875, 192.666656494140625, 6.666663646697998046875),
            Vec3fEq(460, 56.66664886474609375, 51.999996185302734375)))
        << mPath;

    // Moved up by 50, the ground takes its avoid area along: the same way round, 50 higher.
    btTransform lifted = mTransform;
    lifted.getOrigin().setZ(50);
    mNavigator->updateObject(ObjectId(instance->mCollisionShape.get()), ObjectShapes(instance), lifted, nullptr);
    mNavigator->settle(std::chrono::nanoseconds::zero(), nullptr);
    mNavigator->settle(mSettings.mMinUpdateInterval, nullptr);
    mNavigator->update(mPlayerPosition, nullptr);
    mNavigator->wait(WaitConditionType::allJobsDone, &mListener);

    mPath.clear();
    mOut = std::back_inserter(mPath);
    EXPECT_EQ(
        findPath(*mNavigator, mAgentBounds, mStart, mEnd, Flag_walk, mAreaCosts, mEndTolerance, {}, mOut).mStatus,
        Status::Success
    );

    EXPECT_THAT(mPath,
        ElementsAre( //
            Vec3fEq(56.66664886474609375, 460, 101.999996185302734375),
            Vec3fEq(192.666656494140625, 249.3332977294921875, 56.666663646697998046875),
            Vec3fEq(249.3332977294921875, 192.666656494140625, 56.666663646697998046875),
            Vec3fEq(460, 56.66664886474609375, 101.999996185302734375)))
        << mPath;
}

/// **An object that is gone holds no avoid area**: one added again under its id with another area leaves alone what
/// was made since where the old area stood, as a shape's freed address is given out again.
TEST_F(DetourNavigatorNavigatorTest, removed_object_should_forget_its_avoid_shape) {
    const auto here = makeAvoidedGround();
    const auto away = makeAvoidedGround();
    const std::int32_t firstOwner = 0;
    const std::int32_t secondOwner = 0;
    const ObjectId first(&firstOwner);
    const ObjectId second(&secondOwner);
    const btTransform far(btMatrix3x3::getIdentity(), btVector3(4096, 4096, 0));

    ASSERT_TRUE(mNavigator->addAgent(mAgentBounds));
    mNavigator->addObject(first, ObjectShapes(here), mTransform, ObjectPlacement::Placed, nullptr);
    mNavigator->removeObject(first, nullptr);
    mNavigator->addObject(second, ObjectShapes(here), mTransform, ObjectPlacement::Placed, nullptr);
    mNavigator->addObject(first, ObjectShapes(away), far, ObjectPlacement::Placed, nullptr);
    mNavigator->update(mPlayerPosition, nullptr);
    mNavigator->wait(WaitConditionType::allJobsDone, &mListener);

    EXPECT_EQ(
        findPath(*mNavigator, mAgentBounds, mStart, mEnd, Flag_walk, mAreaCosts, mEndTolerance, {}, mOut).mStatus,
        Status::Success
    );
    EXPECT_EQ(mPath.size(), 4u) << mPath;
}

/// **An object the navigator was never given is nothing to move or to remove**: the scene keeps out what actors walk
/// through, and says of every object alike that it moved or went. The avoid area across the way stays another's.
TEST_F(DetourNavigatorNavigatorTest, object_never_added_should_be_nothing_to_update_or_remove) {
    const auto ground = makeAvoidedGround();
    const auto unknown = makeAvoidedGround();
    const std::int32_t owner = 0;
    const std::int32_t unknownOwner = 0;

    ASSERT_TRUE(mNavigator->addAgent(mAgentBounds));
    mNavigator->addObject(ObjectId(&owner), ObjectShapes(ground), mTransform, ObjectPlacement::Placed, nullptr);
    mNavigator->update(mPlayerPosition, nullptr);
    mNavigator->wait(WaitConditionType::allJobsDone, &mListener);
    const Version version = mNavigator->getNavMesh(mAgentBounds)->lockConst()->getVersion();

    mNavigator->updateObject(ObjectId(&unknownOwner), ObjectShapes(unknown), mTransform, nullptr);
    mNavigator->removeObject(ObjectId(&unknownOwner), nullptr);
    mNavigator->update(mPlayerPosition, nullptr);
    mNavigator->wait(WaitConditionType::allJobsDone, &mListener);

    EXPECT_EQ(mNavigator->getNavMesh(mAgentBounds)->lockConst()->getVersion(), version);
    EXPECT_EQ(
        findPath(*mNavigator, mAgentBounds, mStart, mEnd, Flag_walk, mAreaCosts, mEndTolerance, {}, mOut).mStatus,
        Status::Success
    );
    EXPECT_EQ(mPath.size(), 4u) << mPath;
}

/// **An id added again without a removal takes its new avoid area for the old one**: the area across the way goes,
/// and the one away is the id's.
TEST_F(DetourNavigatorNavigatorTest, object_added_again_should_replace_its_avoid_shape) {
    const auto here = makeAvoidedGround();
    const auto away = makeAvoidedGround();
    const std::int32_t owner = 0;
    const ObjectId id(&owner);
    const btTransform far(btMatrix3x3::getIdentity(), btVector3(4096, 4096, 0));

    ASSERT_TRUE(mNavigator->addAgent(mAgentBounds));
    mNavigator->addObject(id, ObjectShapes(here), mTransform, ObjectPlacement::Placed, nullptr);
    mNavigator->addObject(id, ObjectShapes(away), far, ObjectPlacement::Placed, nullptr);
    mNavigator->update(mPlayerPosition, nullptr);
    mNavigator->wait(WaitConditionType::allJobsDone, &mListener);

    EXPECT_EQ(
        findPath(*mNavigator, mAgentBounds, mStart, mEnd, Flag_walk, mAreaCosts, mEndTolerance, {}, mOut).mStatus,
        Status::Success
    );
    EXPECT_EQ(mPath.size(), 2u) << mPath;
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

    ASSERT_TRUE(mNavigator->addAgent(mAgentBounds));
    mNavigator->addWater(mCellPosition, cellSize, 300, nullptr);
    mNavigator->addHeightfield(mCellPosition, cellSize, surface, nullptr);
    mNavigator->update(mPlayerPosition, nullptr);
    mNavigator->wait(WaitConditionType::allJobsDone, &mListener);

    mStart.x() = 256;
    mStart.z() = 300;
    mEnd.x() = 256;
    mEnd.z() = 300;

    EXPECT_EQ(
        findPath(*mNavigator, mAgentBounds, mStart, mEnd, Flag_swim, mAreaCosts, mEndTolerance, {}, mOut).mStatus,
        Status::Success
    );

    EXPECT_THAT(mPath,
        ElementsAre( //
            Vec3fEq(256, 460, 185.3333282470703125), Vec3fEq(256, 56.66664886474609375, 185.3333282470703125)))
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

    ASSERT_TRUE(mNavigator->addAgent(mAgentBounds));
    mNavigator->addWater(mCellPosition, cellSize, -25, nullptr);
    mNavigator->addHeightfield(mCellPosition, cellSize, surface, nullptr);
    mNavigator->update(mPlayerPosition, nullptr);
    mNavigator->wait(WaitConditionType::allJobsDone, &mListener);

    mStart.x() = 256;
    mEnd.x() = 256;

    EXPECT_EQ(
        findPath(*mNavigator, mAgentBounds, mStart, mEnd, Flag_swim | Flag_walk, mAreaCosts, mEndTolerance, {}, mOut)
            .mStatus,
        Status::Success
    );

    EXPECT_THAT(mPath,
        ElementsAre( //
            Vec3fEq(256, 460, -129.4098663330078125), Vec3fEq(256, 56.66664886474609375, -30.0000133514404296875)))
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

    ASSERT_TRUE(mNavigator->addAgent(mAgentBounds));
    mNavigator->addHeightfield(mCellPosition, cellSize, surface, nullptr);
    mNavigator->addWater(mCellPosition, std::numeric_limits<std::int32_t>::max(), -25, nullptr);
    mNavigator->update(mPlayerPosition, nullptr);
    mNavigator->wait(WaitConditionType::allJobsDone, &mListener);

    mStart.x() = 256;
    mEnd.x() = 256;

    EXPECT_EQ(
        findPath(*mNavigator, mAgentBounds, mStart, mEnd, Flag_swim | Flag_walk, mAreaCosts, mEndTolerance, {}, mOut)
            .mStatus,
        Status::Success
    );

    EXPECT_THAT(
        mPath,
        ElementsAre(
            Vec3fEq(256, 460, -129.4098663330078125), Vec3fEq(256, 56.66664886474609375, -30.0000133514404296875)
        )
    ) << mPath;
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

    ASSERT_TRUE(mNavigator->addAgent(mAgentBounds));
    mNavigator->addWater(mCellPosition, cellSize, -25, nullptr);
    mNavigator->addHeightfield(mCellPosition, cellSize, surface, nullptr);
    mNavigator->update(mPlayerPosition, nullptr);
    mNavigator->wait(WaitConditionType::allJobsDone, &mListener);

    mStart.x() = 256;
    mEnd.x() = 256;

    EXPECT_EQ(
        findPath(*mNavigator, mAgentBounds, mStart, mEnd, Flag_walk, mAreaCosts, mEndTolerance, {}, mOut).mStatus,
        Status::Success
    );

    EXPECT_THAT(mPath,
        ElementsAre( //
            Vec3fEq(256, 460, -129.4098663330078125), Vec3fEq(256, 56.66664886474609375, -30.0000133514404296875)))
        << mPath;
}

TEST_F(DetourNavigatorNavigatorTest, update_object_remove_and_update_then_find_path_should_return_path) {
    CollisionShapeInstance heightfield(makeSquareHeightfieldTerrainShape(defaultHeightfieldDataScalar));
    heightfield.shape().setLocalScaling(btVector3(128, 128, 1));

    const btTransform transform{ btMatrix3x3::getIdentity(), btVector3(256, 256, -50) };

    ASSERT_TRUE(mNavigator->addAgent(mAgentBounds));
    mNavigator->addObject(
        ObjectId(&heightfield.shape()), ObjectShapes(heightfield.instance()), transform, ObjectPlacement::Placed,
        nullptr
    );
    mNavigator->update(mPlayerPosition, nullptr);
    mNavigator->wait(WaitConditionType::allJobsDone, &mListener);

    mNavigator->removeObject(ObjectId(&heightfield.shape()), nullptr);
    mNavigator->update(mPlayerPosition, nullptr);
    mNavigator->wait(WaitConditionType::allJobsDone, &mListener);

    mNavigator->addObject(
        ObjectId(&heightfield.shape()), ObjectShapes(heightfield.instance()), transform, ObjectPlacement::Placed,
        nullptr
    );
    mNavigator->update(mPlayerPosition, nullptr);
    mNavigator->wait(WaitConditionType::allJobsDone, &mListener);

    EXPECT_EQ(
        findPath(*mNavigator, mAgentBounds, mStart, mEnd, Flag_walk, mAreaCosts, mEndTolerance, {}, mOut).mStatus,
        Status::Success
    );

    EXPECT_THAT(mPath,
        ElementsAre( //
            Vec3fEq(56.66664886474609375, 460, 1.99999392032623291015625),
            Vec3fEq(460, 56.66664886474609375, 1.99999392032623291015625)))
        << mPath;
}

TEST_F(DetourNavigatorNavigatorTest, update_heightfield_remove_and_update_then_find_path_should_return_path) {
    const HeightfieldSurface surface = makeSquareHeightfieldSurface(defaultHeightfieldData);
    const std::int32_t cellSize = heightfieldTileSize * static_cast<std::int32_t>(surface.mSize - 1);

    ASSERT_TRUE(mNavigator->addAgent(mAgentBounds));
    mNavigator->addHeightfield(mCellPosition, cellSize, surface, nullptr);
    mNavigator->update(mPlayerPosition, nullptr);
    mNavigator->wait(WaitConditionType::allJobsDone, &mListener);

    mNavigator->removeHeightfield(mCellPosition, nullptr);
    mNavigator->update(mPlayerPosition, nullptr);
    mNavigator->wait(WaitConditionType::allJobsDone, &mListener);

    mNavigator->addHeightfield(mCellPosition, cellSize, surface, nullptr);
    mNavigator->update(mPlayerPosition, nullptr);
    mNavigator->wait(WaitConditionType::allJobsDone, &mListener);

    EXPECT_EQ(
        findPath(*mNavigator, mAgentBounds, mStart, mEnd, Flag_walk, mAreaCosts, mEndTolerance, {}, mOut).mStatus,
        Status::Success
    );

    EXPECT_THAT(mPath,
        ElementsAre( //
            Vec3fEq(56.66664886474609375, 460, 1.99999392032623291015625),
            Vec3fEq(460, 56.66664886474609375, 1.99999392032623291015625)))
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

    ASSERT_TRUE(mNavigator->addAgent(mAgentBounds));
    mNavigator->addHeightfield(mCellPosition, cellSize, surface, nullptr);
    mNavigator->update(mPlayerPosition, nullptr);
    mNavigator->wait(WaitConditionType::allJobsDone, &mListener);

    Misc::Rng::init(42);

    const auto result = findRandomPointAroundCircle(*mNavigator, mAgentBounds, mStart, 100.0, Flag_walk, []() {
        return Misc::Rng::rollClosedProbability();
    });

    ASSERT_TRUE(result.has_value());

    EXPECT_THAT(*result, Vec3fEq(70.35845947265625, 335.592041015625, -2.6667339801788330078125, 1)) << *result;

    const auto distance = (*result - mStart).length();

    EXPECT_NEAR(distance, 125.80865478515625, 1) << distance;
}

TEST_F(DetourNavigatorNavigatorTest, multiple_threads_should_lock_tiles) {
    mSettings.mAsyncNavMeshUpdaterThreads = 2;
    mNavigator = std::make_unique<NavigatorImpl>(
        mSettings, std::make_unique<NavMeshTileStore>(TestingOpenMW::currentTestDirPath() / "navmesh"), mBudget
    );

    const HeightfieldSurface surface = makeSquareHeightfieldSurface(defaultHeightfieldData);
    const std::int32_t cellSize = heightfieldTileSize * static_cast<std::int32_t>(surface.mSize - 1);
    const btVector3 shift = getHeightfieldShift(mCellPosition, cellSize, surface.mMinHeight, surface.mMaxHeight);

    std::vector<CollisionShapeInstance<btBoxShape>> boxes;
    std::generate_n(std::back_inserter(boxes), 100, [] {
        return CollisionShapeInstance<btBoxShape>(std::make_unique<btBoxShape>(btVector3(20, 20, 100)));
    });

    ASSERT_TRUE(mNavigator->addAgent(mAgentBounds));

    mNavigator->addHeightfield(mCellPosition, cellSize, surface, nullptr);

    for (std::size_t i = 0; i < boxes.size(); ++i) {
        const btScalar diameter = static_cast<btScalar>(i) * 10;
        const btTransform transform(
            btMatrix3x3::getIdentity(), btVector3(shift.x() + diameter, shift.y() + diameter, diameter)
        );
        mNavigator->addObject(
            ObjectId(&boxes[i].shape()), ObjectShapes(boxes[i].instance()), transform, ObjectPlacement::Placed, nullptr
        );
    }

    std::this_thread::sleep_for(std::chrono::microseconds(1));

    for (std::size_t i = 0; i < boxes.size(); ++i) {
        const btScalar diameter = static_cast<btScalar>(i) * 10 + 1;
        const btTransform transform(
            btMatrix3x3::getIdentity(), btVector3(shift.x() + diameter, shift.y() + diameter, diameter)
        );
        mNavigator->updateObject(ObjectId(&boxes[i].shape()), ObjectShapes(boxes[i].instance()), transform, nullptr);
    }

    mNavigator->settle(std::chrono::nanoseconds::zero(), nullptr);
    mNavigator->settle(mSettings.mMinUpdateInterval, nullptr);
    mNavigator->update(mPlayerPosition, nullptr);
    mNavigator->wait(WaitConditionType::allJobsDone, &mListener);

    EXPECT_EQ(
        findPath(*mNavigator, mAgentBounds, mStart, mEnd, Flag_walk, mAreaCosts, mEndTolerance, {}, mOut).mStatus,
        Status::Success
    );

    EXPECT_THAT(mPath,
        ElementsAre( //
            Vec3fEq(56.66664886474609375, 460, 1.99999392032623291015625),
            Vec3fEq(181.33331298828125, 215.33331298828125, -20.6666717529296875),
            Vec3fEq(215.33331298828125, 181.33331298828125, -20.6666717529296875),
            Vec3fEq(460, 56.66664886474609375, 1.99999392032623291015625)))
        << mPath;
}

TEST_F(DetourNavigatorNavigatorTest, update_then_raycast_should_return_position) {
    const HeightfieldSurface surface = makeSquareHeightfieldSurface(defaultHeightfieldData);
    const std::int32_t cellSize = heightfieldTileSize * static_cast<std::int32_t>(surface.mSize - 1);

    ASSERT_TRUE(mNavigator->addAgent(mAgentBounds));
    mNavigator->addHeightfield(mCellPosition, cellSize, surface, nullptr);
    mNavigator->update(mPlayerPosition, nullptr);
    mNavigator->wait(WaitConditionType::allJobsDone, &mListener);

    const osg::Vec3f start(57, 460, 1);
    const osg::Vec3f end(460, 57, 1);
    const auto result = raycast(*mNavigator, mAgentBounds, start, end, Flag_walk);

    ASSERT_THAT(result, Optional(Vec3fEq(end.x(), end.y(), 1.95257937908172607421875)))
        << (result ? *result : osg::Vec3f());
}

TEST_F(
    DetourNavigatorNavigatorTest,
    update_for_oscillating_object_that_does_not_change_navmesh_should_not_trigger_navmesh_update
) {
    const HeightfieldSurface surface = makeSquareHeightfieldSurface(defaultHeightfieldData);
    const std::int32_t cellSize = heightfieldTileSize * static_cast<std::int32_t>(surface.mSize - 1);

    CollisionShapeInstance oscillatingBox(std::make_unique<btBoxShape>(btVector3(20, 20, 20)));
    const btVector3 oscillatingBoxShapePosition(288, 288, 400);
    CollisionShapeInstance borderBox(std::make_unique<btBoxShape>(btVector3(50, 50, 50)));

    ASSERT_TRUE(mNavigator->addAgent(mAgentBounds));
    mNavigator->addHeightfield(mCellPosition, cellSize, surface, nullptr);
    mNavigator->addObject(
        ObjectId(&oscillatingBox.shape()), ObjectShapes(oscillatingBox.instance()),
        btTransform(btMatrix3x3::getIdentity(), oscillatingBoxShapePosition), ObjectPlacement::Placed, nullptr
    );
    // add this box to make navmesh bound box independent from oscillatingBoxShape rotations
    mNavigator->addObject(
        ObjectId(&borderBox.shape()), ObjectShapes(borderBox.instance()),
        btTransform(btMatrix3x3::getIdentity(), oscillatingBoxShapePosition + btVector3(0, 0, 200)),
        ObjectPlacement::Placed, nullptr
    );
    mNavigator->update(mPlayerPosition, nullptr);
    mNavigator->wait(WaitConditionType::allJobsDone, &mListener);

    const Version expectedVersion{ .mGeneration = 1, .mRevision = 4 };

    const auto navMeshes = mNavigator->getNavMeshes();
    ASSERT_EQ(navMeshes.size(), 1);
    ASSERT_EQ(navMeshes.begin()->second->lockConst()->getVersion(), expectedVersion);

    for (std::int32_t n = 0; n < 10; ++n) {
        const btTransform transform(
            btQuaternion(btVector3(0, 0, 1), n * 2 * osg::PI / 10), oscillatingBoxShapePosition
        );
        mNavigator->updateObject(
            ObjectId(&oscillatingBox.shape()), ObjectShapes(oscillatingBox.instance()), transform, nullptr
        );
        mNavigator->update(mPlayerPosition, nullptr);
        mNavigator->wait(WaitConditionType::allJobsDone, &mListener);
    }

    ASSERT_EQ(navMeshes.size(), 1);
    ASSERT_EQ(navMeshes.begin()->second->lockConst()->getVersion(), expectedVersion);
}

TEST_F(DetourNavigatorNavigatorTest, should_provide_path_over_flat_heightfield) {
    const HeightfieldPlane plane{ 100 };
    const std::int32_t cellSize = heightfieldTileSize * 4;

    ASSERT_TRUE(mNavigator->addAgent(mAgentBounds));
    mNavigator->addHeightfield(mCellPosition, cellSize, plane, nullptr);
    mNavigator->update(mPlayerPosition, nullptr);
    mNavigator->wait(WaitConditionType::requiredTilesPresent, &mListener);

    EXPECT_EQ(
        findPath(*mNavigator, mAgentBounds, mStart, mEnd, Flag_walk, mAreaCosts, mEndTolerance, {}, mOut).mStatus,
        Status::Success
    );

    EXPECT_THAT(mPath,
        ElementsAre( //
            Vec3fEq(56.66664886474609375, 460, 102), Vec3fEq(460, 56.66664886474609375, 102)))
        << mPath;
}

TEST_F(DetourNavigatorNavigatorTest, for_not_reachable_destination_find_path_should_provide_partial_path) {
    const HeightfieldSurface surface = makeSquareHeightfieldSurface(defaultHeightfieldData);
    const std::int32_t cellSize = heightfieldTileSize * static_cast<std::int32_t>(surface.mSize - 1);

    CollisionShapeInstance compound(std::make_unique<btCompoundShape>());
    compound.shape().addChildShape(
        btTransform(btMatrix3x3::getIdentity(), btVector3(204, -204, 0)), new btBoxShape(btVector3(200, 200, 1000))
    );

    ASSERT_TRUE(mNavigator->addAgent(mAgentBounds));
    mNavigator->addHeightfield(mCellPosition, cellSize, surface, nullptr);
    mNavigator->addObject(
        ObjectId(&compound.shape()), ObjectShapes(compound.instance()), mTransform, ObjectPlacement::Placed, nullptr
    );
    mNavigator->update(mPlayerPosition, nullptr);
    mNavigator->wait(WaitConditionType::allJobsDone, &mListener);

    EXPECT_EQ(
        findPath(*mNavigator, mAgentBounds, mStart, mEnd, Flag_walk, mAreaCosts, mEndTolerance, {}, mOut).mStatus,
        Status::PartialPath
    );

    EXPECT_THAT(mPath,
        ElementsAre( //
            Vec3fEq(56.66664886474609375, 460, -2.5371119976043701171875), Vec3fEq(222, 290, -71.33342742919921875)))
        << mPath;
}

TEST_F(DetourNavigatorNavigatorTest, end_tolerance_should_extent_available_destinations) {
    const HeightfieldSurface surface = makeSquareHeightfieldSurface(defaultHeightfieldData);
    const std::int32_t cellSize = heightfieldTileSize * static_cast<std::int32_t>(surface.mSize - 1);

    CollisionShapeInstance compound(std::make_unique<btCompoundShape>());
    compound.shape().addChildShape(
        btTransform(btMatrix3x3::getIdentity(), btVector3(204, -204, 0)), new btBoxShape(btVector3(100, 100, 1000))
    );

    ASSERT_TRUE(mNavigator->addAgent(mAgentBounds));
    mNavigator->addHeightfield(mCellPosition, cellSize, surface, nullptr);
    mNavigator->addObject(
        ObjectId(&compound.shape()), ObjectShapes(compound.instance()), mTransform, ObjectPlacement::Placed, nullptr
    );
    mNavigator->update(mPlayerPosition, nullptr);
    mNavigator->wait(WaitConditionType::allJobsDone, &mListener);

    // The end is looked for in a box four half extents wide, 4 * 29 = 116 units, and the tolerance wider. Without one,
    // or with too short a one, the box misses the ground nearest the end, and the path ends at ground farther off.
    for (const float endTolerance : { 0.0f, 10.0f }) {
        SCOPED_TRACE(endTolerance);
        mPath.clear();
        mOut = std::back_inserter(mPath);
        EXPECT_EQ(
            findPath(*mNavigator, mAgentBounds, mStart, mEnd, Flag_walk, mAreaCosts, endTolerance, {}, mOut).mStatus,
            Status::Success
        );
        EXPECT_THAT(mPath,
            ElementsAre( //
                Vec3fEq(56.66664886474609375, 460, -2.5371119976043701171875),
                Vec3fEq(324, 188.000030517578125, -48.66677093505859375)))
            << mPath;
    }

    mPath.clear();
    mOut = std::back_inserter(mPath);
    EXPECT_EQ(
        findPath(*mNavigator, mAgentBounds, mStart, mEnd, Flag_walk, mAreaCosts, 50.0f, {}, mOut).mStatus,
        Status::Success
    );

    EXPECT_THAT(mPath,
        ElementsAre( //
            Vec3fEq(56.66664886474609375, 460, -2.5371119976043701171875),
            Vec3fEq(305.999969482421875, 56.66664886474609375, -2.6667406558990478515625)))
        << mPath;
}

TEST_F(DetourNavigatorNavigatorTest, only_one_water_per_cell_is_allowed) {
    const std::int32_t cellSize1 = 100;
    const float level1 = 1;
    const std::int32_t cellSize2 = 200;
    const float level2 = 2;

    ASSERT_TRUE(mNavigator->addAgent(mAgentBounds));
    mNavigator->addWater(mCellPosition, cellSize1, level1, nullptr);
    mNavigator->update(mPlayerPosition, nullptr);
    mNavigator->wait(WaitConditionType::allJobsDone, &mListener);

    const Version version = mNavigator->getNavMesh(mAgentBounds)->lockConst()->getVersion();

    mNavigator->addWater(mCellPosition, cellSize2, level2, nullptr);
    mNavigator->update(mPlayerPosition, nullptr);
    mNavigator->wait(WaitConditionType::allJobsDone, &mListener);

    EXPECT_EQ(mNavigator->getNavMesh(mAgentBounds)->lockConst()->getVersion(), version);
}

std::pair<TilePosition, TilePosition> getMinMax(const RecastMeshTiles& tiles) {
    const auto lessByX = [](const auto& l, const auto& r) { return l.first.x() < r.first.x(); };
    const auto lessByY = [](const auto& l, const auto& r) { return l.first.y() < r.first.y(); };

    const auto [minX, maxX] = std::ranges::minmax_element(tiles, lessByX);
    const auto [minY, maxY] = std::ranges::minmax_element(tiles, lessByY);

    return { TilePosition(minX->first.x(), minY->first.y()), TilePosition(maxX->first.x(), maxY->first.y()) };
}

TEST_F(DetourNavigatorNavigatorTest, update_for_very_big_object_should_be_limited) {
    const auto size = static_cast<float>((1 << 22) - 1);
    CollisionShapeInstance bigBox(std::make_unique<btBoxShape>(btVector3(size, size, 1)));
    const std::optional<CellGridBounds> cellGridBounds = std::nullopt;
    const osg::Vec3f playerPosition(32, 1024, 0);

    mNavigator->updateBounds(mWorldspace, cellGridBounds, playerPosition, nullptr);
    ASSERT_TRUE(mNavigator->addAgent(mAgentBounds));
    mNavigator->addObject(
        ObjectId(&bigBox.shape()), ObjectShapes(bigBox.instance()), btTransform::getIdentity(), ObjectPlacement::Placed,
        nullptr
    );

    bool updated = false;
    std::condition_variable updateFinished;
    std::mutex mutex;

    std::thread thread([&] {
        auto guard = mNavigator->makeUpdateGuard();
        mNavigator->update(playerPosition, guard.get());
        std::scoped_lock lock(mutex);
        updated = true;
        updateFinished.notify_all();
    });

    {
        std::unique_lock lock(mutex);
        updateFinished.wait_for(lock, std::chrono::seconds(10), [&] { return updated; });
        ASSERT_TRUE(updated);
    }

    thread.join();

    mNavigator->wait(WaitConditionType::allJobsDone, &mListener);

    const auto recastMeshTiles = mNavigator->getRecastMeshTiles();
    ASSERT_EQ(recastMeshTiles.size(), 1033);
    EXPECT_EQ(getMinMax(recastMeshTiles), std::pair(TilePosition(-18, -17), TilePosition(18, 19)));

    const auto navMesh = mNavigator->getNavMesh(mAgentBounds);
    ASSERT_NE(navMesh, nullptr);

    std::size_t usedNavMeshTiles = 0;
    navMesh->lockConst()->forEachUsedTile([&](const auto&...) { ++usedNavMeshTiles; });
    EXPECT_EQ(usedNavMeshTiles, 1024);
}

TEST_F(DetourNavigatorNavigatorTest, update_should_be_limited_by_cell_grid_bounds) {
    const auto size = static_cast<float>((1 << 22) - 1);
    CollisionShapeInstance bigBox(std::make_unique<btBoxShape>(btVector3(size, size, 1)));
    const CellGridBounds cellGridBounds{
        .mCenter = osg::Vec2i(0, 0),
        .mHalfSize = 1,
    };
    const osg::Vec3f playerPosition(32, 1024, 0);

    mNavigator->updateBounds(mWorldspace, cellGridBounds, playerPosition, nullptr);
    ASSERT_TRUE(mNavigator->addAgent(mAgentBounds));
    mNavigator->addObject(
        ObjectId(&bigBox.shape()), ObjectShapes(bigBox.instance()), btTransform::getIdentity(), ObjectPlacement::Placed,
        nullptr
    );

    bool updated = false;
    std::condition_variable updateFinished;
    std::mutex mutex;

    std::thread thread([&] {
        auto guard = mNavigator->makeUpdateGuard();
        mNavigator->update(playerPosition, guard.get());
        std::scoped_lock lock(mutex);
        updated = true;
        updateFinished.notify_all();
    });

    {
        std::unique_lock lock(mutex);
        updateFinished.wait_for(lock, std::chrono::seconds(10), [&] { return updated; });
        ASSERT_TRUE(updated);
    }

    thread.join();

    mNavigator->wait(WaitConditionType::allJobsDone, &mListener);

    const auto recastMeshTiles = mNavigator->getRecastMeshTiles();
    ASSERT_EQ(recastMeshTiles.size(), 854);
    EXPECT_EQ(getMinMax(recastMeshTiles), std::pair(TilePosition(-12, -12), TilePosition(18, 19)));

    const auto navMesh = mNavigator->getNavMesh(mAgentBounds);
    ASSERT_NE(navMesh, nullptr);

    std::size_t usedNavMeshTiles = 0;
    navMesh->lockConst()->forEachUsedTile([&](const auto&...) { ++usedNavMeshTiles; });
    EXPECT_EQ(usedNavMeshTiles, 854);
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

    ASSERT_TRUE(mNavigator->addAgent(mAgentBounds));
    mNavigator->addHeightfield(mCellPosition, cellSize, surface, nullptr);
    mNavigator->update(mPlayerPosition, nullptr);
    mNavigator->wait(WaitConditionType::allJobsDone, &mListener);

    const osg::Vec3f start(56, 56, 12);
    const osg::Vec3f end(464, 464, 12);

    EXPECT_EQ(
        findPath(*mNavigator, mAgentBounds, start, end, Flag_walk, mAreaCosts, mEndTolerance, {}, mOut).mStatus,
        Status::Success
    );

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

    ASSERT_TRUE(mNavigator->addAgent(mAgentBounds));
    mNavigator->addHeightfield(mCellPosition, cellSize, surface, nullptr);
    mNavigator->update(mPlayerPosition, nullptr);
    mNavigator->wait(WaitConditionType::allJobsDone, &mListener);

    const osg::Vec3f start(56, 56, 12);
    const osg::Vec3f end(464, 464, 12);

    EXPECT_EQ(
        findPath(*mNavigator, mAgentBounds, start, end, Flag_walk, mAreaCosts, mEndTolerance, {}, mOut).mStatus,
        Status::Success
    );

    EXPECT_THAT(mPath,
        ElementsAre( //
            Vec3fEq(56.66664886474609375, 56.66664886474609375, 8.66659259796142578125),
            Vec3fEq(385.33331298828125, 79.33331298828125, 8.66659259796142578125),
            Vec3fEq(430.666656494140625, 124.66664886474609375, 8.66659259796142578125),
            Vec3fEq(463.999969482421875, 463.999969482421875, 8.66659259796142578125)))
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

    ASSERT_TRUE(mNavigator->addAgent(mAgentBounds));
    mNavigator->addHeightfield(mCellPosition, cellSize, surface, nullptr);
    mNavigator->update(mPlayerPosition, nullptr);
    mNavigator->wait(WaitConditionType::allJobsDone, &mListener);

    const std::vector<osg::Vec3f> checkpoints = {
        osg::Vec3f(400, 70, 12),
    };

    const osg::Vec3f start(56, 56, 12);
    const osg::Vec3f end(464, 464, 12);

    EXPECT_EQ(
        findPath(*mNavigator, mAgentBounds, start, end, Flag_walk, mAreaCosts, mEndTolerance, checkpoints, mOut)
            .mStatus,
        Status::Success
    );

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

    ASSERT_TRUE(mNavigator->addAgent(mAgentBounds));
    mNavigator->addHeightfield(mCellPosition, cellSize, surface, nullptr);
    mNavigator->update(mPlayerPosition, nullptr);
    mNavigator->wait(WaitConditionType::allJobsDone, &mListener);

    const std::vector<osg::Vec3f> checkpoints = {
        osg::Vec3f(400, 70, 10000),
        osg::Vec3f(256, 256, 1000),
        osg::Vec3f(-1000, -1000, 0),
    };

    const osg::Vec3f start(56, 56, 12);
    const osg::Vec3f end(464, 464, 12);

    EXPECT_EQ(
        findPath(*mNavigator, mAgentBounds, start, end, Flag_walk, mAreaCosts, mEndTolerance, checkpoints, mOut)
            .mStatus,
        Status::Success
    );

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
    const Settings settings = makeSettings();
    Resource::CacheBudget budget(Resource::CacheBudget::sUnbounded);
    NavigatorImpl navigator(settings, nullptr, budget);
    EXPECT_FALSE(navigator.addAgent(GetParam()));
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
    AgentBounds{ .mShapeType = CollisionShapeType::Aabb, .mHalfExtents = osg::Vec3f(2043.54f, 2043.54f, 11.34f) },
    AgentBounds{ .mShapeType = CollisionShapeType::RotatingBox, .mHalfExtents = osg::Vec3f(2890, 1, 11.34f) },
    AgentBounds{ .mShapeType = CollisionShapeType::Cylinder, .mHalfExtents = osg::Vec3f(2890, 2890, 11.34f) },
};

INSTANTIATE_TEST_SUITE_P(
    NotSupportedAgentBounds,
    DetourNavigatorNavigatorNotSupportedAgentBoundsTest,
    ValuesIn(notSupportedAgentBounds)
);

TEST_F(DetourNavigatorNavigatorTest, find_nearest_nav_mesh_position_should_return_nav_mesh_position) {
    const HeightfieldSurface surface = makeSquareHeightfieldSurface(defaultHeightfieldData);
    const std::int32_t cellSize = heightfieldTileSize * static_cast<std::int32_t>(surface.mSize - 1);

    ASSERT_TRUE(mNavigator->addAgent(mAgentBounds));
    auto updateGuard = mNavigator->makeUpdateGuard();
    mNavigator->addHeightfield(mCellPosition, cellSize, surface, updateGuard.get());
    mNavigator->update(mPlayerPosition, updateGuard.get());
    updateGuard.reset();
    mNavigator->wait(WaitConditionType::requiredTilesPresent, &mListener);

    const osg::Vec3f position(250, 250, 0);
    const osg::Vec3f searchAreaHalfExtents(1000, 1000, 1000);
    EXPECT_THAT(
        findNearestNavMeshPosition(*mNavigator, mAgentBounds, position, searchAreaHalfExtents, Flag_walk),
        Optional(Vec3fEq(250, 250, -62.5186))
    );
}

TEST_F(DetourNavigatorNavigatorTest, find_nearest_nav_mesh_position_should_return_nullopt_when_too_far) {
    const HeightfieldSurface surface = makeSquareHeightfieldSurface(defaultHeightfieldData);
    const std::int32_t cellSize = heightfieldTileSize * static_cast<std::int32_t>(surface.mSize - 1);

    ASSERT_TRUE(mNavigator->addAgent(mAgentBounds));
    auto updateGuard = mNavigator->makeUpdateGuard();
    mNavigator->addHeightfield(mCellPosition, cellSize, surface, updateGuard.get());
    mNavigator->update(mPlayerPosition, updateGuard.get());
    updateGuard.reset();
    mNavigator->wait(WaitConditionType::requiredTilesPresent, &mListener);

    const osg::Vec3f position(250, 250, 250);
    const osg::Vec3f searchAreaHalfExtents(100, 100, 100);
    EXPECT_EQ(
        findNearestNavMeshPosition(*mNavigator, mAgentBounds, position, searchAreaHalfExtents, Flag_walk), std::nullopt
    );
}

TEST_F(DetourNavigatorNavigatorTest, find_nearest_nav_mesh_position_should_return_nullopt_when_flags_do_not_match) {
    const HeightfieldSurface surface = makeSquareHeightfieldSurface(defaultHeightfieldData);
    const std::int32_t cellSize = heightfieldTileSize * static_cast<std::int32_t>(surface.mSize - 1);

    ASSERT_TRUE(mNavigator->addAgent(mAgentBounds));
    auto updateGuard = mNavigator->makeUpdateGuard();
    mNavigator->addHeightfield(mCellPosition, cellSize, surface, updateGuard.get());
    mNavigator->update(mPlayerPosition, updateGuard.get());
    updateGuard.reset();
    mNavigator->wait(WaitConditionType::requiredTilesPresent, &mListener);

    const osg::Vec3f position(250, 250, 0);
    const osg::Vec3f searchAreaHalfExtents(1000, 1000, 1000);
    EXPECT_EQ(
        findNearestNavMeshPosition(*mNavigator, mAgentBounds, position, searchAreaHalfExtents, Flag_swim), std::nullopt
    );
}

TEST_F(DetourNavigatorNavigatorTest, should_not_post_jobs_for_tiles_outside_processing_range) {
    CollisionShapeInstance compound(std::make_unique<btCompoundShape>());
    compound.shape().addChildShape(
        btTransform(btMatrix3x3::getIdentity(), btVector3(0, 0, 0)), new btBoxShape(btVector3(20, 20, 100))
    );

    const btTransform transform{ btMatrix3x3::getIdentity(), btVector3(100512, 256, 0) };

    ASSERT_TRUE(mNavigator->addAgent(mAgentBounds));
    mNavigator->addObject(
        ObjectId(&compound.shape()), ObjectShapes(compound.instance()), transform, ObjectPlacement::Placed, nullptr
    );
    mNavigator->update(mPlayerPosition, nullptr);
    mNavigator->wait(WaitConditionType::allJobsDone, &mListener);

    EXPECT_EQ(mNavigator->getStats().mUpdater.mPosted, 0);
}

TEST_F(DetourNavigatorNavigatorTest, should_add_jobs_for_tiles_when_they_get_in_range) {
    CollisionShapeInstance compound(std::make_unique<btCompoundShape>());
    compound.shape().addChildShape(
        btTransform(btMatrix3x3::getIdentity(), btVector3(0, 0, 0)), new btBoxShape(btVector3(20, 20, 100))
    );

    const btTransform transform{ btMatrix3x3::getIdentity(), btVector3(100512, 256, 0) };

    ASSERT_TRUE(mNavigator->addAgent(mAgentBounds));
    mNavigator->addObject(
        ObjectId(&compound.shape()), ObjectShapes(compound.instance()), transform, ObjectPlacement::Placed, nullptr
    );
    mNavigator->update(mPlayerPosition, nullptr);
    mNavigator->wait(WaitConditionType::allJobsDone, &mListener);

    EXPECT_EQ(mNavigator->getStats().mUpdater.mPosted, 0);

    mNavigator->update(osg::Vec3f(100512, 256, 0), nullptr);
    mNavigator->wait(WaitConditionType::allJobsDone, &mListener);

    EXPECT_EQ(mNavigator->getStats().mUpdater.mPosted, 1);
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

    ASSERT_TRUE(mNavigator->addAgent(mAgentBounds));
    auto updateGuard = mNavigator->makeUpdateGuard();
    mNavigator->addHeightfield(mCellPosition, cellSize, surface, updateGuard.get());
    mNavigator->update(mPlayerPosition, updateGuard.get());
    updateGuard.reset();
    mNavigator->wait(WaitConditionType::requiredTilesPresent, &mListener);

    const osg::Vec3f start{ 52, 460, 1001 };
    const osg::Vec3f end{ 460, 52, 1001 };

    EXPECT_EQ(
        findPath(*mNavigator, mAgentBounds, start, end, Flag_walk, mAreaCosts, mEndTolerance, {}, mOut).mStatus,
        Status::Success
    );

    EXPECT_THAT(mPath,
        ElementsAre( //
            Vec3fEq(56.66664886474609375, 460, 1019.870361328125),
            Vec3fEq(460, 56.66664886474609375, 1019.870361328125)))
        << mPath;
}

struct DetourNavigatorUpdateTest : TestWithParam<std::function<void(Navigator&)>> {};

std::vector<TilePosition> getUsedTiles(const NavMeshCacheItem& navMesh) {
    std::vector<TilePosition> result;
    navMesh.forEachUsedTile([&](const TilePosition& position, const auto&...) { result.push_back(position); });
    return result;
}

TEST_P(DetourNavigatorUpdateTest, update_should_change_covered_area_when_player_moves) {
    Loading::Listener listener;
    Settings settings = makeSettings();
    settings.mMaxTilesNumber = 5;
    Resource::CacheBudget budget(Resource::CacheBudget::sUnbounded);
    NavigatorImpl navigator(settings, nullptr, budget);
    const AgentBounds agentBounds{ .mShapeType = CollisionShapeType::Aabb, .mHalfExtents = { 29, 29, 66 } };
    ASSERT_TRUE(navigator.addAgent(agentBounds));

    GetParam()(navigator);

    {
        auto updateGuard = navigator.makeUpdateGuard();
        navigator.update(osg::Vec3f(3000, 3000, 0), updateGuard.get());
    }

    navigator.wait(WaitConditionType::allJobsDone, &listener);

    {
        const auto navMesh = navigator.getNavMesh(agentBounds);
        ASSERT_NE(navMesh, nullptr);

        const TilePosition expectedTiles[] = { { 3, 4 }, { 4, 3 }, { 4, 4 }, { 4, 5 }, { 5, 4 } };
        const auto usedTiles = getUsedTiles(*navMesh->lockConst());
        EXPECT_THAT(usedTiles, UnorderedElementsAreArray(expectedTiles)) << usedTiles;
    }

    {
        auto updateGuard = navigator.makeUpdateGuard();
        navigator.update(osg::Vec3f(4000, 3000, 0), updateGuard.get());
    }

    navigator.wait(WaitConditionType::allJobsDone, &listener);

    {
        const auto navMesh = navigator.getNavMesh(agentBounds);
        ASSERT_NE(navMesh, nullptr);

        const TilePosition expectedTiles[] = { { 4, 4 }, { 5, 3 }, { 5, 4 }, { 5, 5 }, { 6, 4 } };
        const auto usedTiles = getUsedTiles(*navMesh->lockConst());
        EXPECT_THAT(usedTiles, UnorderedElementsAreArray(expectedTiles)) << usedTiles;
    }
}

TEST_P(DetourNavigatorUpdateTest, update_should_change_covered_area_when_player_moves_without_waiting_for_all) {
    Loading::Listener listener;
    Settings settings = makeSettings();
    settings.mMaxTilesNumber = 1;
    settings.mWaitUntilMinDistanceToPlayer = 1;
    Resource::CacheBudget budget(Resource::CacheBudget::sUnbounded);
    NavigatorImpl navigator(settings, nullptr, budget);
    const AgentBounds agentBounds{ .mShapeType = CollisionShapeType::Aabb, .mHalfExtents = { 29, 29, 66 } };
    ASSERT_TRUE(navigator.addAgent(agentBounds));

    GetParam()(navigator);

    {
        auto updateGuard = navigator.makeUpdateGuard();
        navigator.update(osg::Vec3f(3000, 3000, 0), updateGuard.get());
    }

    navigator.wait(WaitConditionType::requiredTilesPresent, &listener);

    {
        const auto navMesh = navigator.getNavMesh(agentBounds);
        ASSERT_NE(navMesh, nullptr);

        const TilePosition expectedTile(4, 4);
        const auto usedTiles = getUsedTiles(*navMesh->lockConst());
        EXPECT_THAT(usedTiles, Contains(expectedTile)) << usedTiles;
    }

    {
        auto updateGuard = navigator.makeUpdateGuard();
        navigator.update(osg::Vec3f(6000, 3000, 0), updateGuard.get());
    }

    navigator.wait(WaitConditionType::requiredTilesPresent, &listener);

    {
        const auto navMesh = navigator.getNavMesh(agentBounds);
        ASSERT_NE(navMesh, nullptr);

        const TilePosition expectedTile(8, 4);
        const auto usedTiles = getUsedTiles(*navMesh->lockConst());
        EXPECT_THAT(usedTiles, Contains(expectedTile)) << usedTiles;
    }
}

TEST_P(DetourNavigatorUpdateTest, update_should_change_covered_area_when_player_moves_with_db) {
    Loading::Listener listener;
    Settings settings = makeSettings();
    settings.mMaxTilesNumber = 1;
    settings.mWaitUntilMinDistanceToPlayer = 1;
    Resource::CacheBudget budget(Resource::CacheBudget::sUnbounded);
    NavigatorImpl navigator(
        settings, std::make_unique<NavMeshTileStore>(TestingOpenMW::currentTestDirPath() / "navmesh"), budget
    );
    const AgentBounds agentBounds{ .mShapeType = CollisionShapeType::Aabb, .mHalfExtents = { 29, 29, 66 } };
    ASSERT_TRUE(navigator.addAgent(agentBounds));

    GetParam()(navigator);

    {
        auto updateGuard = navigator.makeUpdateGuard();
        navigator.update(osg::Vec3f(3000, 3000, 0), updateGuard.get());
    }

    navigator.wait(WaitConditionType::requiredTilesPresent, &listener);

    {
        const auto navMesh = navigator.getNavMesh(agentBounds);
        ASSERT_NE(navMesh, nullptr);

        const TilePosition expectedTile(4, 4);
        const auto usedTiles = getUsedTiles(*navMesh->lockConst());
        EXPECT_THAT(usedTiles, Contains(expectedTile)) << usedTiles;
    }

    {
        auto updateGuard = navigator.makeUpdateGuard();
        navigator.update(osg::Vec3f(6000, 3000, 0), updateGuard.get());
    }

    navigator.wait(WaitConditionType::requiredTilesPresent, &listener);

    {
        const auto navMesh = navigator.getNavMesh(agentBounds);
        ASSERT_NE(navMesh, nullptr);

        const TilePosition expectedTile(8, 4);
        const auto usedTiles = getUsedTiles(*navMesh->lockConst());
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
            .mMinHeight = -1,
            .mMaxHeight = 1,
        };
        const std::int32_t cellSize = heightfieldTileSize * static_cast<std::int32_t>(surface.mSize - 1);
        navigator.addHeightfield(cellPosition, cellSize, surface, nullptr);
    }
};

struct AddHeightfieldPlane {
    void operator()(Navigator& navigator) const {
        const osg::Vec2i cellPosition(0, 0);
        const HeightfieldPlane plane{ .mHeight = 0 };
        const std::int32_t cellSize = 8192;
        navigator.addHeightfield(cellPosition, cellSize, plane, nullptr);
    }
};

struct AddWater {
    void operator()(Navigator& navigator) const {
        const osg::Vec2i cellPosition(0, 0);
        const float level = 0;
        const std::int32_t cellSize = 8192;
        navigator.addWater(cellPosition, cellSize, level, nullptr);
    }
};

struct AddObject {
    const float mSize = 8192;
    CollisionShapeInstance<btBoxShape> mBox{ std::make_unique<btBoxShape>(btVector3(mSize, mSize, 1)) };

    void operator()(Navigator& navigator) const {
        navigator.addObject(
            ObjectId(&mBox.shape()), ObjectShapes(mBox.instance()), btTransform::getIdentity(), ObjectPlacement::Placed,
            nullptr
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
