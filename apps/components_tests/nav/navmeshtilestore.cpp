#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <ios>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include <gtest/gtest.h>

#include <BulletCollision/CollisionShapes/btBoxShape.h>
#include <BulletCollision/CollisionShapes/btCompoundShape.h>

#include <components/contentstore/key.hpp>
#include <components/contentstore/store.hpp>
#include <components/misc/bytebuffer.hpp>
#include <components/misc/compression.hpp>
#include <components/nav/scene/scene.hpp>
#include <components/nav/store/navmeshtilestore.hpp>
#include <components/nav/store/tilekey.hpp>
#include <components/nav/tile/agentvoxels.hpp>
#include <components/nav/tile/buildsettings.hpp>
#include <components/nav/tile/tilegeometry.hpp>
#include <components/nav/tile/tilemesh.hpp>
#include <components/nav/tile/tileposition.hpp>
#include <components/nav/types/agentbounds.hpp>
#include <components/nav/types/heightfieldshape.hpp>
#include <components/nav/types/objectid.hpp>
#include <components/nav/types/objectplacement.hpp>
#include <components/testing/util.hpp>

#include "settings.hpp"
#include "voxelscene.hpp"

namespace Nav {
namespace {
/// What a tile is made of, each part one the key must follow.
struct TileInput {
    Settings mSettings = Tests::makeSettings();
    AgentBounds mAgentBounds{ .mShapeType = CollisionShapeType::Aabb, .mHalfExtents = { 29, 29, 66 } };
    std::array<float, 4> mHeights{ 0, 10, 20, 30 };
    float mWaterLevel = -25;
    btVector3 mBoxHalfExtents{ 100, 100, 20 };
    float mBoxX = 0;
    bool mIsAvoided = false;
    float mScale = 1;
};

btTransform at(const btScalar x, const btScalar y = 0, const btScalar z = 0) {
    return btTransform(btMatrix3x3::getIdentity(), btVector3(x, y, z));
}

/// `input`'s land and water in cell (0, 0), as the game's scene holds them.
void addLand(Scene& scene, const TileInput& input) {
    const std::int32_t cellSize = 8192;
    SceneEdit edit = scene.edit();
    edit.addHeights(osg::Vec2i(0, 0), cellSize, HeightfieldSurface{ .mHeights = input.mHeights.data(), .mSize = 2 });
    edit.addWater(osg::Vec2i(0, 0), cellSize, input.mWaterLevel);
}

TileGeometry gatherTile(const Scene& scene) {
    Scene::GatherBuffers buffers;
    TileGeometry geometry;
    EXPECT_TRUE(scene.gather(TilePosition(0, 0), buffers, geometry));
    return geometry;
}

ContentStore::Key keyOfGround(const TileInput& input, const Scene& scene) {
    const BuildSettings& settings = input.mSettings.mRecast;
    return makeTileKey(digestGeometry(gatherTile(scene), settings), toVoxels(input.mAgentBounds, settings).value());
}

/// What `input` comes to: a cell's land and water, and a box.
TileGeometry groundOf(const TileInput& input) {
    Scene scene(input.mSettings.mRecast, input.mSettings.mMinUpdateInterval);
    addLand(scene, input);
    // Scaled as the game scales an object's collision, by the shape's own scaling.
    const auto box = std::make_shared<btBoxShape>(input.mBoxHalfExtents);
    box->setLocalScaling(btVector3(input.mScale, input.mScale, input.mScale));
    const ObjectShape shape{ .mGround = box, .mAvoid = input.mIsAvoided ? box : nullptr };
    scene.edit().add(ObjectId(box.get()), shape, at(input.mBoxX), ObjectPlacement::Placed);
    return gatherTile(scene);
}

ContentStore::Key keyOf(const TileInput& input) {
    const BuildSettings& settings = input.mSettings.mRecast;
    return makeTileKey(digestGeometry(groundOf(input), settings), toVoxels(input.mAgentBounds, settings).value());
}

/// The polygons `input` comes to.
TileMesh buildOf(const TileInput& input) {
    const BuildSettings& settings = input.mSettings.mRecast;
    return Tests::build(groundOf(input), toVoxels(input.mAgentBounds, settings).value(), settings);
}

/// **One input is one key, and every part of a tile's input moves it**: the settings, the walker's voxels, and every
/// triangle Recast builds from — the land, the water, and an object's size, place, scale and area. A key a part did
/// not move would hand a changed tile the tile its content had before.
TEST(DetourNavigatorTileStoreTest, eachPartOfATilesInputMovesItsKey) {
    const TileInput base;
    const ContentStore::Key key = keyOf(base);
    EXPECT_EQ(keyOf(base), key) << "the same input keys the same";

    const std::vector<std::pair<const char*, std::function<void(TileInput&)>>> changes{
        { "a build setting", [](TileInput& v) { v.mSettings.mRecast.mMaxClimb += 1; } },
        { "the walker's radius", [](TileInput& v) { v.mAgentBounds.mHalfExtents.x() += 10; } },
        { "the walker's height, and its swim depth", [](TileInput& v) { v.mAgentBounds.mHalfExtents.z() += 10; } },
        { "its swim depth alone", [](TileInput& v) { v.mSettings.mRecast.mSwimHeightScale = 0.1f; } },
        { "a height", [](TileInput& v) { v.mHeights[2] += 1; } },
        { "the water", [](TileInput& v) { v.mWaterLevel += 1; } },
        { "the object's size", [](TileInput& v) { v.mBoxHalfExtents.setZ(21); } },
        { "where the object stands", [](TileInput& v) { v.mBoxX = 50; } },
        { "the area", [](TileInput& v) { v.mIsAvoided = true; } },
        { "the scale", [](TileInput& v) { v.mScale = 2; } },
    };
    for (const auto& [name, change] : changes) {
        TileInput changed = base;
        change(changed);
        EXPECT_NE(keyOf(changed), key) << name;
    }
}

/// **What no polygon depends on moves no key**: a size that comes to the same voxels, and how many polygons a tile may
/// have.
TEST(DetourNavigatorTileStoreTest, whatNoPolygonDependsOnMovesNoKey) {
    const TileInput base;
    const std::vector<std::pair<const char*, std::function<void(TileInput&)>>> changes{
        { "a hair on the walker", [](TileInput& v) { v.mAgentBounds.mHalfExtents += osg::Vec3f(0.1f, 0.1f, 0.1f); } },
        { "a tile's bound", [](TileInput& v) { v.mSettings.mRecast.mMaxPolygons = 512; } },
    };
    for (const auto& [name, change] : changes) {
        TileInput changed = base;
        change(changed);
        EXPECT_EQ(keyOf(changed), keyOf(base)) << name;
        EXPECT_EQ(buildOf(changed), buildOf(base)) << name;
    }
}

/// **The objects' order is no part of the key**: two starts that load one content add a tile's objects in
/// different orders, and the triangles they make are sorted.
TEST(DetourNavigatorTileStoreTest, theOrderObjectsWereAddedInIsNoPartOfTheKey) {
    const TileInput input;
    const auto first = std::make_shared<btBoxShape>(btVector3(100, 100, 20));
    const auto second = std::make_shared<btBoxShape>(btVector3(40, 40, 60));
    const auto keyAdding = [&](const std::shared_ptr<btBoxShape>& a, const std::shared_ptr<btBoxShape>& b) {
        Scene scene(input.mSettings.mRecast, input.mSettings.mMinUpdateInterval);
        for (const std::shared_ptr<btBoxShape>& box : { a, b }) {
            scene.edit().add(
                ObjectId(box.get()), { .mGround = box }, at(box == first ? 0 : 300), ObjectPlacement::Placed
            );
        }
        return keyOfGround(input, scene);
    };
    EXPECT_EQ(keyAdding(first, second), keyAdding(second, first));
}

/// **An animated part's pose moves the key, and the pose it had keys the tile it had**: a model whose
/// collision has a moving part, a door's leaf or a lift, stands at one transform through every pose. The part is a box
/// inside a compound, moved 200 units up and back as an animation moves it.
TEST(DetourNavigatorTileStoreTest, anAnimatedPartsPoseMovesTheKeyAndItsFormerPoseKeysTheFormerTile) {
    const TileInput input;
    btBoxShape part(btVector3(100, 100, 20));
    const auto lift = std::make_shared<btCompoundShape>();
    lift->addChildShape(at(0), &part);
    Scene scene(input.mSettings.mRecast, input.mSettings.mMinUpdateInterval);
    addLand(scene, input);
    const ObjectId id(lift.get());
    scene.edit().add(id, { .mGround = lift }, at(0), ObjectPlacement::Placed);
    const auto poseAt = [&](const btScalar height) {
        lift->updateChildTransform(0, at(0, 0, height));
        SceneEdit edit = scene.edit();
        edit.move(id, at(0));
        edit.settle(std::chrono::nanoseconds::zero());
        edit.settle(input.mSettings.mMinUpdateInterval);
    };
    const ContentStore::Key down = keyOfGround(input, scene);

    poseAt(200);
    EXPECT_NE(keyOfGround(input, scene), down);

    poseAt(0);
    EXPECT_EQ(keyOfGround(input, scene), down);
}

/// **An object a script brings moves the key, and taking it away again keys the tile without it**, as a
/// house the player has built, or a bridge a quest raises, comes and goes: the tile with it is another
/// tile, and the tile without it the one stored before it came.
TEST(DetourNavigatorTileStoreTest, anObjectAScriptAddsMovesTheKeyAndItsRemovalRestoresIt) {
    const TileInput input;
    const auto house = std::make_shared<btBoxShape>(btVector3(300, 300, 200));
    Scene scene(input.mSettings.mRecast, input.mSettings.mMinUpdateInterval);
    addLand(scene, input);
    const ContentStore::Key without = keyOfGround(input, scene);

    scene.edit().add(ObjectId(house.get()), { .mGround = house }, at(1000, 1000), ObjectPlacement::Placed);
    EXPECT_NE(keyOfGround(input, scene), without);

    scene.edit().remove(ObjectId(house.get()));
    EXPECT_EQ(keyOfGround(input, scene), without);
}

/// **A tile written is read back whole by another store on the same folder**, one with no mesh like any other, and a
/// payload that does not read is discarded, its file gone, so the tile made again is written in its place.
TEST(DetourNavigatorTileStoreTest, aWrittenTileReadsBackAndAPayloadThatDoesNotReadIsDiscarded) {
    const TileInput input;
    const TileMesh made = buildOf(input);
    ASSERT_FALSE(made.isEmpty());
    const ContentStore::Key key = keyOf(input);
    const ContentStore::Key keyOfNone = keyOf(TileInput{ .mBoxX = 50 });
    ASSERT_NE(keyOfNone, key);

    const std::filesystem::path folder = TestingOpenMW::currentTestDirPath() / "navmesh";
    {
        NavMeshTileStore store(folder);
        EXPECT_FALSE(store.holds(key));
        store.write(key, made);
        store.write(keyOfNone, TileMesh());
    }

    NavMeshTileStore store(folder);
    ASSERT_TRUE(store.holds(key));
    EXPECT_EQ(store.read(key), made);
    EXPECT_EQ(store.read(keyOfNone), TileMesh());

    // Payloads of a whole length and digest that are no tile, as a fault in this code would write one: the store's
    // own file, under the key and the version. The one states a size past what it could hold, the other unpacks to
    // bytes that are no block.
    const std::vector<std::byte> packed = Misc::compress(std::vector<std::byte>(64, std::byte{ 7 }));
    const Misc::ByteBuffer payloads[]
        = { Misc::ByteBuffer(64, std::byte{ 7 }), Misc::ByteBuffer(packed.begin(), packed.end()) };
    for (std::size_t i = 0; i < std::size(payloads); ++i) {
        const std::filesystem::path spoilt = TestingOpenMW::currentTestDirPath() / ("spoilt" + std::to_string(i));
        {
            static constexpr std::array<std::uint32_t, 1> sVersions{ NavMeshTileStore::sVersion };
            ContentStore::Store raw(spoilt, ContentStore::Policy{ .mVersions = sVersions });
            raw.write(
                ContentStore::Filed{ .mKey = key,
                    .mKind = 0,
                    .mVersion = NavMeshTileStore::sVersion,
                    .mPayload = payloads[i],
                    .mSegmentEnds = {} }
            );
        }
        NavMeshTileStore refusing(spoilt);
        ASSERT_TRUE(refusing.holds(key));
        EXPECT_EQ(refusing.read(key), std::nullopt);
        refusing.flush();
        EXPECT_FALSE(refusing.holds(key)) << "the file stands";
    }
}

/// **The version holds what makes a tile and its key**: a tile made from a fixed input, and the key of that
/// input, digested beside `NavMeshTileStore::sVersion`. A change to the key's layout, the gathering, the collision,
/// a stage or Recast that moves either fails here until the version moves, and the stored tiles of the version
/// before are then never read.
TEST(DetourNavigatorTileVersionTest, theTileVersionRecordsWhatMakesATileAndItsKey) {
    const TileInput input;
    const TileMesh made = buildOf(input);
    const ContentStore::Key key = keyOf(input);
    ContentStore::Digest digest("guard", 0);
    digest.add(made.getBytes());

    constexpr std::uint32_t recordedVersion = 6;
    constexpr std::uint64_t recordedTile = 0xd12f8f467e58d3eb;
    constexpr std::uint64_t recordedKey = 0xa203eb422f5a9d92;
    EXPECT_EQ(NavMeshTileStore::sVersion, recordedVersion) << "a version raised without its digests recorded again";
    EXPECT_EQ(digest.getKey().mHash[0], recordedTile) << "the tile moved under version " << NavMeshTileStore::sVersion
                                                      << ", 0x" << std::hex << digest.getKey().mHash[0];
    EXPECT_EQ(key.mHash[0], recordedKey) << "the key moved under version " << NavMeshTileStore::sVersion << ", 0x"
                                         << std::hex << key.mHash[0];
}
} // namespace
} // namespace Nav
