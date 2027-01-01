#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <vector>

#include <gtest/gtest.h>

#include <BulletCollision/CollisionShapes/btBoxShape.h>
#include <BulletCollision/CollisionShapes/btBvhTriangleMeshShape.h>
#include <BulletCollision/CollisionShapes/btCompoundShape.h>
#include <BulletCollision/CollisionShapes/btHeightfieldTerrainShape.h>
#include <BulletCollision/CollisionShapes/btScaledBvhTriangleMeshShape.h>
#include <BulletCollision/CollisionShapes/btSphereShape.h>
#include <BulletCollision/CollisionShapes/btTriangleMesh.h>
#include <glm/geometric.hpp>

#include <components/bullethelpers/heightfield.hpp>
#include <components/bullethelpers/processtrianglecallback.hpp>
#include <components/common/math/glmcompare.hpp> // IWYU pragma: keep: glm's operator<=>, which the sorts call
#include <components/contentstore/key.hpp>
#include <components/convert/convert.hpp>
#include <components/nav/scene/collecttriangles.hpp>
#include <components/nav/scene/scene.hpp>
#include <components/nav/store/tilekey.hpp>
#include <components/nav/tile/groundbuilder.hpp>
#include <components/nav/tile/settingsutils.hpp>
#include <components/nav/tile/tilebounds.hpp>
#include <components/nav/tile/tilegeometry.hpp>
#include <components/testing/allocations.hpp>

#include "settings.hpp"

namespace Nav {
namespace {
using Triangle = std::array<glm::vec3, 3>;

constexpr std::chrono::milliseconds sRest(250);
constexpr std::int32_t sNoBounds = std::numeric_limits<std::int32_t>::max();

TileRange makeRange(
    const std::int32_t beginX,
    const std::int32_t beginY,
    const std::int32_t endX,
    const std::int32_t endY
) {
    return TileRange{ .mBegin = TilePosition(beginX, beginY), .mEnd = TilePosition(endX, endY) };
}

/// The triangles of a tile, each from its least corner and otherwise as it is wound, in order.
std::vector<Triangle> getTriangles(const TileGeometry& geometry) {
    std::vector<Triangle> triangles;
    for (std::size_t i = 0; i < geometry.mIndices.size(); i += 3) {
        Triangle& triangle = triangles.emplace_back();
        for (std::size_t j = 0; j < 3; ++j) {
            triangle[j] = geometry.mVertices[static_cast<std::size_t>(geometry.mIndices[i + j])];
        }
        std::ranges::rotate(triangle, std::ranges::min_element(triangle));
    }
    std::ranges::sort(triangles);
    return triangles;
}

/// How high the normal of `triangle` points, by its winding.
float getRise(const Triangle& triangle) {
    return (glm::cross(triangle[1] - triangle[0], triangle[2] - triangle[0])).z;
}

struct NavSceneTest : testing::Test {
    /// A tile is 725.33 to a side, and its border 181.33.
    const BuildSettings mSettings = Tests::makeSettings().mRecast;
    const float mSide = getRealTileSize(mSettings);
    Scene mScene{ mSettings, sRest };
    const std::shared_ptr<btBoxShape> mBox = std::make_shared<btBoxShape>(btVector3(20, 20, 100));
    const ObjectId mId{ mBox.get() };

    /// In the middle of tile (`tiles`, 0), so in no other's border.
    btTransform at(const std::int32_t tiles, const btScalar z = 0) const {
        return btTransform(btMatrix3x3::getIdentity(), btVector3((tiles + 0.5) * mSide, 0.5 * mSide, z));
    }

    TileGeometry gather(const TilePosition& tile) const {
        Scene::GatherBuffers buffers;
        TileGeometry geometry;
        EXPECT_TRUE(mScene.gather(tile, buffers, geometry));
        return geometry;
    }

    bool isGround(const TilePosition& tile) const {
        Scene::GatherBuffers buffers;
        TileGeometry geometry;
        return mScene.gather(tile, buffers, geometry);
    }

    /// How high the top of what stands in the tile is.
    float getTop(const TilePosition& tile) const {
        const TileGeometry geometry = gather(tile);
        float top = std::numeric_limits<float>::lowest();
        for (const glm::vec3& vertex : geometry.mVertices) {
            top = std::max(top, vertex.z);
        }
        return top;
    }

    std::vector<TileRange> takeChanged() {
        std::vector<TileRange> changed;
        mScene.edit().takeChanged(changed);
        return changed;
    }
};

TEST_F(NavSceneTest, anObjectStandsInTheTilesWhoseBorderItReaches) {
    EXPECT_FALSE(isGround({ 0, 0 }));
    EXPECT_TRUE(mScene.getRange().isEmpty());

    mScene.edit().add(
        mId, { .mGround = mBox }, btTransform(btMatrix3x3::getIdentity(), btVector3(0, 400, 0)), ObjectPlacement::Placed
    );
    EXPECT_EQ(mScene.getRange(), makeRange(-1, 0, 1, 1));
    EXPECT_EQ(takeChanged(), (std::vector<TileRange>{ makeRange(-1, 0, 1, 1) }));
    EXPECT_TRUE(isGround({ 0, 0 }));
    EXPECT_TRUE(isGround({ -1, 0 }));
    EXPECT_FALSE(isGround({ 1, 0 }));
    EXPECT_FALSE(isGround({ 0, -1 }));

    // From the tile's own corner, and the world's height.
    const TileGeometry left = gather({ -1, 0 });
    ASSERT_EQ(left.mVertices.size(), 8u);
    EXPECT_FLOAT_EQ(left.mVertices.front().x, mSide - 20);
    EXPECT_FLOAT_EQ(left.mVertices.front().y, 380);
    EXPECT_FLOAT_EQ(left.mVertices.front().z, -100);

    mScene.edit().remove(mId);
    EXPECT_FALSE(isGround({ 0, 0 }));
    EXPECT_EQ(takeChanged(), (std::vector<TileRange>{ makeRange(-1, 0, 1, 1) }));
    EXPECT_EQ(takeChanged(), std::vector<TileRange>());
    EXPECT_EQ(mScene.getStats().mObjects, 0u);
}

/// **An object stands where it last rested** (`docs/navigator.md`): each step tells, or lets the world run, and says
/// how high the box stands after it.
TEST_F(NavSceneTest, anObjectStandsWhereItLastRested) {
    using namespace std::chrono_literals;
    mScene.edit().add(mId, { .mGround = mBox }, at(0), ObjectPlacement::Placed);
    takeChanged();

    const struct {
        const char* mName = nullptr;
        std::optional<float> mTold;
        std::chrono::nanoseconds mElapsed{};
        float mTop = 0;
        bool mChanges = false;
    } steps[] = {
        { "told and seen", 5.0f, 0ns, 100, false },
        { "a paused world", std::nullopt, 0ns, 100, false },
        { "told again, which starts the rest anew", 6.0f, 249ms, 100, false },
        { "told the same, which does not", 6.0f, 250ms - 1ns, 100, false },
        { "rested", std::nullopt, 1ns, 106, true },
        { "told where it rests", 6.0f, 1h, 106, false },
        { "told away", 9.0f, 0ns, 106, false },
        { "and back where it rests", 6.0f, 0ns, 106, false },
        { "so nothing is left to rest", std::nullopt, 1h, 106, false },
    };

    for (const auto& [name, told, elapsed, top, changes] : steps) {
        SCOPED_TRACE(name);
        {
            SceneEdit edit = mScene.edit();
            if (told.has_value()) {
                edit.move(mId, at(0, *told));
            }
            edit.settle(elapsed);
            EXPECT_EQ(edit.hasChanged(), changes);
        }
        EXPECT_EQ(getTop({ 0, 0 }), top);
        EXPECT_EQ(takeChanged().size(), changes ? 1u : 0u);
    }
}

TEST_F(NavSceneTest, anObjectThatRestsElsewhereChangesTheTilesItLeftAndThoseItCameTo) {
    mScene.edit().add(mId, { .mGround = mBox }, at(0), ObjectPlacement::Placed);
    takeChanged();
    SceneEdit edit = mScene.edit();
    edit.move(mId, at(3));
    edit.settle(sRest);
    edit.settle(sRest);
    std::vector<TileRange> changed;
    edit.takeChanged(changed);
    EXPECT_EQ(changed, (std::vector<TileRange>{ makeRange(0, 0, 1, 1), makeRange(3, 0, 4, 1) }));
    EXPECT_EQ(edit.getRange(), makeRange(3, 0, 4, 1));
}

/// One removed or cleared away while it stirs is nothing to settle, and one never added nothing to tell of.
TEST_F(NavSceneTest, anObjectThatIsGoneStirsNoMore) {
    const auto rest = [&] {
        mScene.edit().settle(sRest);
        mScene.edit().settle(sRest);
    };
    mScene.edit().move(mId, at(0));
    mScene.edit().remove(mId);
    for (const bool clears : { false, true }) {
        SCOPED_TRACE(clears);
        mScene.edit().add(mId, { .mGround = mBox }, at(0), ObjectPlacement::Placed);
        mScene.edit().move(mId, at(1));
        if (clears) {
            mScene.edit().clear();
        } else {
            mScene.edit().remove(mId);
        }
        takeChanged();
        rest();
        EXPECT_EQ(takeChanged(), std::vector<TileRange>());
        EXPECT_TRUE(mScene.getRange().isEmpty());
    }
}

/// **A tile holds what moved** where an object in it was added as moved or came to rest elsewhere, whatever else stands
/// in it, and another tile does not.
TEST_F(NavSceneTest, aTileTellsWhetherItHoldsWhatMoved) {
    const auto other = std::make_shared<btBoxShape>(btVector3(20, 20, 100));
    const auto third = std::make_shared<btBoxShape>(btVector3(20, 20, 100));
    mScene.edit().add(mId, { .mGround = mBox }, at(0), ObjectPlacement::Placed);
    mScene.edit().add(ObjectId(other.get()), { .mGround = other }, at(2), ObjectPlacement::Placed);
    mScene.edit().add(ObjectId(third.get()), { .mGround = third }, at(4), ObjectPlacement::Moved);
    EXPECT_FALSE(gather({ 0, 0 }).mHoldsMoved);
    EXPECT_FALSE(gather({ 2, 0 }).mHoldsMoved);
    EXPECT_TRUE(gather({ 4, 0 }).mHoldsMoved);

    mScene.edit().move(mId, at(0, 5));
    mScene.edit().settle(sRest);
    EXPECT_FALSE(gather({ 0, 0 }).mHoldsMoved) << "it stands where it was placed";
    mScene.edit().settle(sRest);
    EXPECT_TRUE(gather({ 0, 0 }).mHoldsMoved);
    EXPECT_FALSE(gather({ 2, 0 }).mHoldsMoved);
}

/// **A tile is gathered from the parts as they were told**: a compound a quarter turn about the vertical, whose one
/// part an animation moves 30 units along the shape's own axis and 200 up. The scene goes on with the part where it was
/// until it is told of it and it has rested.
TEST_F(NavSceneTest, aPartStandsWhereItWasTold) {
    btBoxShape part(btVector3(20, 10, 100));
    const auto compound = std::make_shared<btCompoundShape>();
    compound->addChildShape(btTransform::getIdentity(), &part);
    const ObjectId id(compound.get());
    const btTransform pose(btQuaternion(btVector3(0, 0, 1), SIMD_HALF_PI), at(0).getOrigin());
    mScene.edit().add(id, { .mGround = compound }, pose, ObjectPlacement::Placed);
    const std::vector<glm::vec3> before = gather({ 0, 0 }).mVertices;
    const auto lowest = std::ranges::min_element(before, {}, [](const glm::vec3& v) { return v.y; });
    EXPECT_NEAR(lowest->y, mSide / 2 - 20, 1e-3f) << "the turn puts its longer side along y";

    compound->updateChildTransform(0, btTransform(btMatrix3x3::getIdentity(), btVector3(30, 0, 200)));
    EXPECT_EQ(gather({ 0, 0 }).mVertices, before);
    mScene.edit().move(id, pose);
    mScene.edit().settle(sRest);
    EXPECT_EQ(gather({ 0, 0 }).mVertices, before);
    mScene.edit().settle(sRest);

    std::vector<glm::vec3> after = gather({ 0, 0 }).mVertices;
    ASSERT_EQ(after.size(), 8u);
    const auto [lowY, highY] = std::ranges::minmax(after, {}, [](const glm::vec3& v) { return v.y; });
    const auto [lowZ, highZ] = std::ranges::minmax(after, {}, [](const glm::vec3& v) { return v.z; });
    EXPECT_NEAR(lowY.y, mSide / 2 + 10, 1e-3f);
    EXPECT_NEAR(highY.y, mSide / 2 + 50, 1e-3f);
    EXPECT_NEAR(lowZ.z, 100, 1e-3f);
    EXPECT_NEAR(highZ.z, 300, 1e-3f);
}

TEST_F(NavSceneTest, whatIsKeptOutOfStandsWithItsObject) {
    const auto avoid = std::make_shared<btBoxShape>(btVector3(5, 5, 5));
    mScene.edit().add(mId, { .mGround = mBox, .mAvoid = avoid }, at(0), ObjectPlacement::Placed);
    const auto countOf
        = [&](const TilePosition& tile, const AreaType area) { return std::ranges::count(gather(tile).mAreas, area); };
    EXPECT_EQ(countOf({ 0, 0 }, AreaType_ground), 12);
    EXPECT_EQ(countOf({ 0, 0 }, AreaType_null), 12);

    mScene.edit().move(mId, at(2));
    mScene.edit().settle(sRest);
    mScene.edit().settle(sRest);
    EXPECT_FALSE(isGround({ 0, 0 }));
    EXPECT_EQ(countOf({ 2, 0 }, AreaType_null), 12);
}

TEST_F(NavSceneTest, anObjectAddedAgainStandsInPlaceOfItself) {
    mScene.edit().add(mId, { .mGround = mBox }, at(0), ObjectPlacement::Placed);
    mScene.edit().add(mId, { .mGround = mBox }, at(2), ObjectPlacement::Placed);
    EXPECT_FALSE(isGround({ 0, 0 }));
    EXPECT_TRUE(isGround({ 2, 0 }));
    EXPECT_EQ(mScene.getStats().mObjects, 1u);
}

/// **A shape the navigator does not take throws, and the scene is as it was.**
/// **An edit opened inside another is part of it**, as where a creature list places its creature while its cell loads.
TEST_F(NavSceneTest, anEditOpenedInsideAnotherIsPartOfIt) {
    EXPECT_FALSE(mScene.isBeingEdited());
    {
        SceneEdit outer = mScene.edit();
        outer.addWater({ 0, 0 }, 8192, 1);
        {
            SceneEdit inner = mScene.edit();
            inner.addWater({ 1, 0 }, 8192, 2);
        }
        EXPECT_TRUE(mScene.isBeingEdited());
        std::vector<TileRange> changed;
        outer.takeChanged(changed);
        EXPECT_EQ(changed.size(), 2u);
    }
    EXPECT_FALSE(mScene.isBeingEdited());
    EXPECT_EQ(mScene.getStats().mWaters, 2u);
}

TEST_F(NavSceneTest, anUnknownShapeThrowsAndChangesNothing) {
    const auto sphere = std::make_shared<btSphereShape>(10);
    mScene.edit().add(mId, { .mGround = mBox }, at(0), ObjectPlacement::Placed);
    takeChanged();
    EXPECT_THROW(mScene.edit().add(mId, { .mGround = sphere }, at(2), ObjectPlacement::Placed), std::invalid_argument);
    EXPECT_TRUE(isGround({ 0, 0 }));
    EXPECT_EQ(takeChanged(), std::vector<TileRange>());
}

/// **A link stands in the tiles whose border reaches either of its ends**, is no ground of theirs, and goes with its
/// owner. A tile is 870 to a side and its border 109.
TEST_F(NavSceneTest, aLinkStandsInTheTilesRoundItsEndsAndGoesWithItsOwner) {
    const Link there{ .mStart = { 10, 10, 0 }, .mEnd = { 900, 10, 0 }, .mArea = AreaType_door };
    const Link back{ .mStart = { 900, 10, 0 }, .mEnd = { 10, 10, 0 }, .mArea = AreaType_door };
    const Link both[] = { there, back };
    mScene.edit().add(mId, { .mGround = mBox }, at(0), ObjectPlacement::Placed);
    takeChanged();
    mScene.edit().setLinks(mId, both);
    const TileRange west = makeRange(-1, -1, 1, 1);
    const TileRange east = makeRange(0, -1, 2, 1);
    EXPECT_EQ(takeChanged(), (std::vector<TileRange>{ west, east, east, west }));
    mScene.edit().setLinks(mId, both);
    EXPECT_EQ(takeChanged(), std::vector<TileRange>()) << "the same again";
    EXPECT_EQ(gather({ 0, 0 }).mLinks, (std::vector<Link>{ there, back }));
    EXPECT_FALSE(isGround({ 1, 0 })) << "a link alone is no ground";

    mScene.edit().setLinks(mId, std::span(both, 1));
    EXPECT_EQ(takeChanged().size(), 6u) << "both ends of the two that went and the one that came";
    mScene.edit().remove(mId);
    EXPECT_EQ(takeChanged(), (std::vector<TileRange>{ makeRange(0, 0, 1, 1), west, east }));

    const std::int32_t pathgrid = 0;
    mScene.edit().addWater({ 0, 0 }, 2048, 0);
    mScene.edit().setLinks(ObjectId(&pathgrid), both);
    EXPECT_EQ(gather({ 0, 0 }).mLinks.size(), 2u);
    EXPECT_EQ(gather({ 1, 0 }).mLinks.size(), 2u);
    mScene.edit().setLinks(ObjectId(&pathgrid), {});
    EXPECT_EQ(gather({ 0, 0 }).mLinks.size(), 0u);
}

/// **Water without bounds is everywhere something stands, below nought as above it**, and alone it is nothing.
TEST_F(NavSceneTest, waterWithoutBoundsIsWhereverThereIsGround) {
    mScene.edit().addWater({ 0, 0 }, sNoBounds, -25);
    EXPECT_FALSE(isGround({ 0, 0 }));
    EXPECT_TRUE(mScene.getRange().isEmpty());

    mScene.edit().add(mId, { .mGround = mBox }, at(-3), ObjectPlacement::Placed);
    const TileGeometry geometry = gather({ -3, 0 });
    ASSERT_EQ(geometry.mWater.size(), 1u);
    EXPECT_EQ(geometry.mWater[0].mLevel, -25);
    // The tile and its border, from the tile's corner.
    EXPECT_NEAR(geometry.mWater[0].mMin.x, -mSide / 4, 1e-2f);
    EXPECT_NEAR(geometry.mWater[0].mMin.y, -mSide / 4, 1e-2f);
    EXPECT_NEAR(geometry.mWater[0].mMax.x, mSide * 5 / 4, 1e-2f);
    EXPECT_NEAR(geometry.mWater[0].mMax.y, mSide * 5 / 4, 1e-2f);

    takeChanged();
    mScene.edit().removeWater({ 0, 0 });
    EXPECT_EQ(takeChanged(), (std::vector<TileRange>{ makeRange(-3, 0, -2, 1) })) << "all that stands";
    EXPECT_TRUE(gather({ -3, 0 }).mWater.empty());
}

TEST_F(NavSceneTest, waterOfACellEndsWithIt) {
    mScene.edit().addWater({ -1, 0 }, 1000, 7);
    // -1000 - 181.33 to 0 + 181.33, and -181.33 to 1181.33.
    EXPECT_EQ(mScene.getRange(), makeRange(-2, -1, 1, 2));
    const TileGeometry geometry = gather({ -1, 0 });
    ASSERT_EQ(geometry.mWater.size(), 1u);
    EXPECT_NEAR(geometry.mWater[0].mMin.x, -mSide / 4, 1e-2f);
    EXPECT_NEAR(geometry.mWater[0].mMin.y, 0, 1e-2f);
    EXPECT_NEAR(geometry.mWater[0].mMax.x, mSide, 1e-2f) << "the cell ends at the tile";
    EXPECT_NEAR(geometry.mWater[0].mMax.y, mSide * 5 / 4, 1e-2f);

    mScene.edit().addWater({ -1, 0 }, 1000, 9);
    ASSERT_EQ(gather({ -1, 0 }).mWater.size(), 1u) << "a cell has one water";
    EXPECT_EQ(gather({ -1, 0 }).mWater[0].mLevel, 9);
    EXPECT_EQ(mScene.getStats().mWaters, 1u);
}

/// **Equal ground is one tile wherever it lies**: the open sea, whose land is flat, is built once and not once a cell.
TEST_F(NavSceneTest, aFlatTileIsTheSameInTheMiddleAndFarOut) {
    constexpr std::int32_t cellSize = 8192;
    // Each cell's fourth tile across and up, which lies in no other cell: 200,000 units is 25 cells.
    const auto getKeyIn = [&](const osg::Vec2i& cell, const std::optional<float> water) {
        SceneEdit edit = mScene.edit();
        edit.clear();
        edit.addHeights(cell, cellSize, HeightfieldPlane{ .mHeight = -2048 });
        if (water.has_value()) {
            edit.addWater(cell, cellSize, *water);
        }
        const auto getFourth = [&](const std::int32_t at) {
            return static_cast<std::int32_t>(std::floor(static_cast<float>(at * cellSize) / mSide)) + 4;
        };
        return digestGeometry(gather({ getFourth(cell.x()), getFourth(cell.y()) }), mSettings);
    };

    for (const std::optional<float> water : { std::optional<float>(), std::optional(-1.0f) }) {
        SCOPED_TRACE(water.has_value());
        const ContentStore::Key middle = getKeyIn({ 0, 0 }, water);
        for (const osg::Vec2i& cell :
            { osg::Vec2i(25, 0), osg::Vec2i(0, -25), osg::Vec2i(-31, 29), osg::Vec2i(7, 3) }) {
            EXPECT_EQ(getKeyIn(cell, water), middle) << cell.x() << ", " << cell.y();
        }
    }
    EXPECT_NE(getKeyIn({ 0, 0 }, std::nullopt), getKeyIn({ 0, 0 }, -1.0f));
    EXPECT_NE(getKeyIn({ 0, 0 }, -2.0f), getKeyIn({ 0, 0 }, -1.0f));
}

/// Tile 11 begins at 7978.67, and the cell ends at 8192: 213.33 from the tile's corner.
TEST_F(NavSceneTest, aCellsEdgeCutsTheTileItCrosses) {
    mScene.edit().addHeights({ 0, 0 }, 8192, HeightfieldPlane{ .mHeight = 3 });
    mScene.edit().addWater({ 0, 0 }, 8192, 7);
    const auto edge = static_cast<float>(8192 - 11 * static_cast<double>(mSide));
    EXPECT_NEAR(edge, 213.333f, 1e-2f);
    const TileBounds box = makeTileBoxWithBorder(mSettings);

    const TileGeometry geometry = gather({ 11, 11 });
    const float low = box.mMin.x;
    EXPECT_EQ(
        geometry.mVertices,
        (std::vector<glm::vec3>{ { low, low, 3 }, { low, edge, 3 }, { edge, low, 3 }, { edge, edge, 3 } })
    );
    ASSERT_EQ(geometry.mWater.size(), 1u);
    EXPECT_EQ(geometry.mWater[0].mMin, box.mMin);
    EXPECT_EQ(geometry.mWater[0].mMax, glm::vec2(edge, edge));
}

/// **Water stands at the level where it last rested**, as an object does: a script may drain a room a little each
/// frame. It keeps its cell and its size, and a cell without water is told nothing.
TEST_F(NavSceneTest, waterStandsAtTheLevelWhereItLastRested) {
    using namespace std::chrono_literals;
    mScene.edit().addWater({ 0, 0 }, sNoBounds, 7);
    mScene.edit().add(mId, { .mGround = mBox }, at(0), ObjectPlacement::Placed);
    takeChanged();

    const struct {
        const char* mName = "";
        std::optional<float> mTold;
        std::chrono::nanoseconds mElapsed{ 0 };
        float mLevel = 0;
        bool mChanges = false;
    } steps[] = {
        { "told and seen", 5.0f, 0ns, 7, false },
        { "told again, which starts the rest anew", 4.0f, 249ms, 7, false },
        { "told the same, which does not", 4.0f, 250ms - 1ns, 7, false },
        { "rested", std::nullopt, 1ns, 4, true },
        { "told away", 9.0f, 0ns, 4, false },
        { "and back where it rests", 4.0f, 0ns, 4, false },
        { "so nothing is left to rest", std::nullopt, 1h, 4, false },
    };

    for (const auto& [name, told, elapsed, level, changes] : steps) {
        SCOPED_TRACE(name);
        const std::uint64_t stamp = mScene.getStamp({ 0, 0 });
        {
            SceneEdit edit = mScene.edit();
            if (told.has_value()) {
                edit.moveWater({ 0, 0 }, *told);
                edit.moveWater({ 1, 0 }, *told);
            }
            edit.settle(elapsed);
            EXPECT_EQ(edit.hasChanged(), changes);
        }
        const TileGeometry geometry = gather({ 0, 0 });
        ASSERT_EQ(geometry.mWater.size(), 1u);
        EXPECT_EQ(geometry.mWater[0].mLevel, level);
        EXPECT_EQ(takeChanged(), changes ? std::vector{ makeRange(0, 0, 1, 1) } : std::vector<TileRange>());
        EXPECT_EQ(mScene.getStamp({ 0, 0 }) != stamp, changes);
    }
}

/// **Land is cut along the diagonals physics cuts it along**, so an actor's feet and its path are on one ground:
/// against Bullet's own shape as the game sets it up, over a cell of 5 heights a side at a cell below nought.
TEST(NavCollectTrianglesTest, landIsCutAsPhysicsCutsIt) {
    constexpr std::size_t side = 5;
    constexpr std::int32_t cellSize = 512;
    std::array<float, side * side> heights{};
    for (std::size_t i = 0; i < heights.size(); ++i) {
        heights[i] = static_cast<float>(i * i % 23);
    }
    const auto [lowest, highest] = std::ranges::minmax(heights);
    btHeightfieldTerrainShape shape(side, side, heights.data(), lowest, highest, 2, false);
    shape.setUseDiamondSubdivision(true);
    shape.setLocalScaling(btVector3(128, 128, 1));
    const osg::Vec2i cell(-2, 1);
    const btVector3 shift = BulletHelpers::getHeightfieldShift(cell.x(), cell.y(), cellSize, lowest, highest);

    const auto order = [](Triangle triangle) {
        std::ranges::sort(triangle);
        return triangle;
    };
    std::vector<Triangle> physics;
    auto callback
        = BulletHelpers::makeProcessTriangleCallback([&](const btVector3* vertices, std::int32_t, std::int32_t) {
              physics.push_back(order(
                  { Convert::makeGlmVec3(vertices[0] + shift), Convert::makeGlmVec3(vertices[1] + shift),
                      Convert::makeGlmVec3(vertices[2] + shift) }
              ));
          });
    shape.processAllTriangles(&callback, btVector3(-1e6, -1e6, -1e6), btVector3(1e6, 1e6, 1e6));
    std::ranges::sort(physics);

    std::vector<GroundTriangle> gathered;
    collectTriangles(
        CellLand{ .mCell = cell,
            .mCellSize = cellSize,
            .mHeights = HeightfieldSurface{ .mHeights = heights.data(), .mSize = side } },
        TileBounds{ .mMin = glm::vec2(-1e4f, -1e4f), .mMax = glm::vec2(1e4f, 1e4f) }, glm::dvec2(), gathered
    );
    std::vector<Triangle> land;
    for (const GroundTriangle& triangle : gathered) {
        EXPECT_EQ(triangle.mArea, AreaType_ground);
        land.push_back(order(triangle.mVertices));
    }
    std::ranges::sort(land);
    ASSERT_EQ(land.size(), 2u * 4u * 4u);
    EXPECT_EQ(land, physics);
}

/// Of a cell's squares a tile has those it reaches, border and all: squares of 128 from -181.33 to 906.67 are 8.
TEST_F(NavSceneTest, aTileHasTheSquaresOfLandItReaches) {
    constexpr std::size_t side = 65;
    const std::vector<float> heights(side * side, 3.0f);
    const HeightfieldSurface surface{ .mHeights = heights.data(), .mSize = side };
    mScene.edit().addHeights({ 0, 0 }, 8192, surface);
    EXPECT_EQ(getTriangles(gather({ 0, 0 })).size(), 2u * 8u * 8u);
    // From 544 to 1632: squares 4 to 12.
    EXPECT_EQ(getTriangles(gather({ 1, 1 })).size(), 2u * 9u * 9u);
    // From 7797.33: squares 60 to 63.
    EXPECT_EQ(getTriangles(gather({ 11, 11 })).size(), 2u * 4u * 4u);
    EXPECT_EQ(getTop({ 1, 1 }), 3);

    mScene.edit().addHeights({ 0, 0 }, 8192, HeightfieldPlane{ .mHeight = 8 });
    EXPECT_EQ(getTriangles(gather({ 1, 1 })).size(), 2u) << "a cell has one land";
    EXPECT_EQ(getTop({ 1, 1 }), 8);
    EXPECT_EQ(mScene.getStats().mLands, 1u);
    mScene.edit().removeHeights({ 0, 0 });
    EXPECT_FALSE(isGround({ 1, 1 }));
}

/// **Whatever ground is made of, its top faces one way**, the one the voxels take for up: a flat of land, of a plane,
/// of a box and of a mesh wound as models are, counter-clockwise from above.
TEST_F(NavSceneTest, theTopOfEveryGroundFacesUp) {
    btTriangleMesh triangles;
    triangles.addTriangle(btVector3(-50, -50, 0), btVector3(50, -50, 0), btVector3(50, 50, 0));
    btBvhTriangleMeshShape mesh(&triangles, true);
    const auto scaled = std::make_shared<btScaledBvhTriangleMeshShape>(&mesh, btVector3(1, 2, 1));
    const std::array<float, 4> heights{ 10, 10, 10, 10 };

    const auto expectTop = [&](const char* name, const std::size_t count, const float height) {
        SCOPED_TRACE(name);
        std::size_t tops = 0;
        for (const Triangle& triangle : getTriangles(gather({ 0, 0 }))) {
            if (std::ranges::all_of(triangle, [&](const glm::vec3& v) { return v.z == height; })) {
                ++tops;
                EXPECT_LT(getRise(triangle), 0) << "Recast's axes are the other hand";
            }
        }
        EXPECT_EQ(tops, count);
        mScene.edit().clear();
    };
    mScene.edit().addHeights({ 0, 0 }, 512, HeightfieldSurface{ .mHeights = heights.data(), .mSize = 2 });
    expectTop("land", 2, 10);
    mScene.edit().addHeights({ 0, 0 }, 512, HeightfieldPlane{ .mHeight = 11 });
    expectTop("a plane", 2, 11);
    mScene.edit().add(mId, { .mGround = mBox }, at(0), ObjectPlacement::Placed);
    expectTop("a box", 2, 100);
    mScene.edit().add(ObjectId(scaled.get()), { .mGround = scaled }, at(0, 12), ObjectPlacement::Placed);
    expectTop("a mesh", 1, 12);
}

/// **A tile has the triangles of a mesh that reach into it, however the mesh is turned and scaled**, and no others: a
/// strip of 40 squares of 100, turned about the vertical and doubled, against each triangle tested by itself.
TEST_F(NavSceneTest, aTileHasTheTrianglesOfAMeshThatReachIt) {
    btTriangleMesh triangles;
    for (std::int32_t i = -20; i < 20; ++i) {
        triangles.addTriangle(btVector3(i * 50, 0, i), btVector3(i * 50 + 50, 0, i), btVector3(i * 50, 50, i));
    }
    btBvhTriangleMeshShape mesh(&triangles, true);
    const auto scaled = std::make_shared<btScaledBvhTriangleMeshShape>(&mesh, btVector3(2, 2, 1));
    for (const btScalar turn : { 0.0, 0.7, 2.5 }) {
        SCOPED_TRACE(turn);
        const btTransform transform(btQuaternion(btVector3(0, 0, 1), turn), btVector3(300, 300, 0));
        mScene.edit().add(ObjectId(scaled.get()), { .mGround = scaled }, transform, ObjectPlacement::Placed);
        std::size_t found = 0;
        const TileRange range = mScene.getRange();
        for (std::int32_t x = range.mBegin.x(); x < range.mEnd.x(); ++x) {
            for (std::int32_t y = range.mBegin.y(); y < range.mEnd.y(); ++y) {
                const TileBounds box = makeTileBoxWithBorder(mSettings);
                const btVector3 corner(x * static_cast<double>(mSide), y * static_cast<double>(mSide), 0);
                std::size_t reaching = 0;
                for (std::int32_t i = -20; i < 20; ++i) {
                    const btVector3 corners[] = { transform(btVector3(i * 100, 0, i)),
                        transform(btVector3(i * 100 + 100, 0, i)), transform(btVector3(i * 100, 100, i)) };
                    reaching += TestTriangleAgainstAabb2(
                                    corners, corner + btVector3(box.mMin.x, box.mMin.y, -100),
                                    corner + btVector3(box.mMax.x, box.mMax.y, 100)
                                )
                        ? 1
                        : 0;
                }
                EXPECT_EQ(getTriangles(gather({ x, y })).size(), reaching) << x << ", " << y;
                found += reaching;
            }
        }
        EXPECT_GE(found, 40u) << "each is in one at the least";
    }
}

/// **A tile gathered again asks the heap for nothing**, as an edit waits on the lock it is gathered under. Of all there
/// is: boxes enough to split the index, a mesh, land, water and a link.
TEST_F(NavSceneTest, gatheringATileAgainAllocatesNothing) {
    std::vector<std::shared_ptr<btBoxShape>> boxes;
    for (std::int32_t i = 0; i < 40; ++i) {
        boxes.push_back(std::make_shared<btBoxShape>(btVector3(20, 20, 100)));
        mScene.edit().add(
            ObjectId(boxes.back().get()), { .mGround = boxes.back() }, at(i % 4), ObjectPlacement::Placed
        );
    }
    btTriangleMesh triangles;
    triangles.addTriangle(btVector3(0, 0, 0), btVector3(500, 0, 0), btVector3(0, 500, 0));
    btBvhTriangleMeshShape unscaled(&triangles, true);
    const auto mesh = std::make_shared<btScaledBvhTriangleMeshShape>(&unscaled, btVector3(1, 1, 1));
    mScene.edit().add(ObjectId(mesh.get()), { .mGround = mesh }, at(0), ObjectPlacement::Placed);
    constexpr std::size_t side = 65;
    const std::vector<float> heights(side * side, 3.0f);
    mScene.edit().addHeights({ 0, 0 }, 8192, HeightfieldSurface{ .mHeights = heights.data(), .mSize = side });
    mScene.edit().addWater({ 0, 0 }, sNoBounds, -25);
    const Link link{ .mStart = { 10, 10, 0 }, .mEnd = { 900, 10, 0 }, .mArea = AreaType_door };
    mScene.edit().setLinks(mId, std::span(&link, 1));

    Scene::GatherBuffers buffers;
    TileGeometry geometry;
    ASSERT_TRUE(mScene.gather({ 0, 0 }, buffers, geometry));
    // Ten boxes, the mesh, and the 8 by 8 squares the tile and its border reach.
    ASSERT_EQ(geometry.mAreas.size(), 10u * 12u + 1u + 2u * 8u * 8u);
    EXPECT_EQ(geometry.mLandTriangles, 2u * 8u * 8u);
    ASSERT_EQ(geometry.mWater.size(), 1u);
    ASSERT_EQ(geometry.mLinks.size(), 1u);
    EXPECT_EQ(TestingOpenMW::allocationsIn([&] { mScene.gather({ 0, 0 }, buffers, geometry); }), 0u);
    EXPECT_EQ(geometry.mAreas.size(), 10u * 12u + 1u + 2u * 8u * 8u);
}

/// **A tile's stamp changes with what stands in it, and only then**, as an overlay draws a tile again by it.
TEST_F(NavSceneTest, aStampChangesWithWhatStandsInTheTile) {
    const auto other = std::make_shared<btBoxShape>(btVector3(20, 20, 100));
    mScene.edit().add(mId, { .mGround = mBox }, at(0), ObjectPlacement::Placed);
    mScene.edit().add(ObjectId(other.get()), { .mGround = other }, at(2), ObjectPlacement::Placed);
    const std::uint64_t here = mScene.getStamp({ 0, 0 });
    const std::uint64_t there = mScene.getStamp({ 2, 0 });
    EXPECT_NE(here, there);
    EXPECT_EQ(mScene.getStamp({ 1, 0 }), 0u);

    mScene.edit().move(mId, at(0, 5));
    mScene.edit().settle(sRest);
    EXPECT_EQ(mScene.getStamp({ 0, 0 }), here);
    mScene.edit().settle(sRest);
    const std::uint64_t moved = mScene.getStamp({ 0, 0 });
    EXPECT_NE(moved, here);
    EXPECT_EQ(mScene.getStamp({ 2, 0 }), there);

    mScene.edit().addWater({ 0, 0 }, sNoBounds, 0);
    EXPECT_NE(mScene.getStamp({ 0, 0 }), moved);
    EXPECT_NE(mScene.getStamp({ 2, 0 }), there);
    mScene.edit().removeWater({ 0, 0 });
    EXPECT_EQ(mScene.getStamp({ 0, 0 }), moved);
}
} // namespace
} // namespace Nav
