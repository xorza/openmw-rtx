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
#include <components/nav/store/tilekey.hpp>
#include <components/nav/store/tilestore.hpp>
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

/// The same triangles are other ground as land than as an object's: under land there is no water.
TEST(DetourNavigatorTileStoreTest, whetherGroundIsLandMovesItsKey) {
    Tests::VoxelScene land;
    land.addLand({ 0, 128 }, { 0, 128 }, 0);
    Tests::VoxelScene object;
    object.addFloor({ 0, 128 }, { 0, 128 }, 0);
    const TileGeometry one = land.gather(0);
    const TileGeometry other = object.gather(0);
    EXPECT_EQ(one.mVertices, other.mVertices);
    EXPECT_EQ(one.mIndices, other.mIndices);
    const BuildSettings settings = Tests::makeGameSettings();
    EXPECT_NE(digestGeometry(one, settings), digestGeometry(other, settings));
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

/// The tile `store` holds under `key`, with nothing of what came with it.
std::optional<TileMesh> readTile(TileStore& store, const ContentStore::Key& key) {
    std::vector<StoredTile> found;
    const TileMesh* const mesh = store.read(key, found);
    return mesh != nullptr ? std::optional(*mesh) : std::nullopt;
}

ContentStore::Key makeKey(const std::uint64_t first) {
    return ContentStore::Key{ .mHash = { first, 0 } };
}

/// The kinds a store's entries have on the disk.
constexpr std::uint32_t sTileKind = 0;
constexpr std::uint32_t sPlaceKind = 1;
constexpr std::uint32_t sIndexKind = 2;

/// The content store under a tile store's folder, for what only a fault would write there.
ContentStore::Store openRaw(const std::filesystem::path& folder) {
    static constexpr std::array sVersions{ TileStore::sVersion, TileStore::sVersion, TileStore::sVersion };
    return ContentStore::Store(folder, ContentStore::Policy{ .mVersions = sVersions });
}

void writeRaw(
    const std::filesystem::path& folder,
    const ContentStore::Key& key,
    const std::uint32_t kind,
    const std::span<const std::byte> payload
) {
    ContentStore::Store raw = openRaw(folder);
    raw.write(
        ContentStore::Filed{ .mKey = key,
            .mKind = kind,
            .mVersion = TileStore::sVersion,
            .mPayload = Misc::ByteBuffer(payload.begin(), payload.end()),
            .mSegmentEnds = {} }
    );
}

bool holdsRaw(const std::filesystem::path& folder, const ContentStore::Key& key, const std::uint32_t kind) {
    return openRaw(folder).holds(key, kind);
}

/// Payloads of a whole length and digest that hold no tile, as a fault in this code would write one: the first states a
/// size past what it could hold, the other unpacks to bytes that are no block.
std::vector<std::vector<std::byte>> makeSpoiltPayloads() {
    return { std::vector<std::byte>(64, std::byte{ 7 }), Misc::compress(std::vector<std::byte>(64, std::byte{ 7 })) };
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
        TileStore store(folder);
        EXPECT_EQ(readTile(store, key), std::nullopt);
        store.write(key, made);
        store.write(keyOfNone, TileMesh());
    }

    TileStore store(folder);
    EXPECT_EQ(readTile(store, key), made);
    EXPECT_EQ(readTile(store, keyOfNone), TileMesh());

    const std::vector<std::vector<std::byte>> payloads = makeSpoiltPayloads();
    for (std::size_t i = 0; i < payloads.size(); ++i) {
        const std::filesystem::path spoilt = TestingOpenMW::currentTestDirPath() / ("spoilt" + std::to_string(i));
        writeRaw(spoilt, key, sTileKind, payloads[i]);
        {
            TileStore refusing(spoilt);
            EXPECT_EQ(readTile(refusing, key), std::nullopt);
        }
        EXPECT_FALSE(holdsRaw(spoilt, key, sTileKind)) << "the file stands";
    }
}

/// **A place comes whole with any of its tiles, and only by the index**: a store that was not told the content reads
/// play's own files alone. A tile two places hold is read off the first.
TEST(DetourNavigatorTileStoreTest, aPlaceIsReadWholeByTheIndexOfItsContent) {
    const TileMesh made = buildOf(TileInput{});
    const StoredTile shared{ .mKey = makeKey(5), .mMesh = made };
    const std::vector<StoredTile> room{ { .mKey = makeKey(3), .mMesh = TileMesh() }, shared };
    const std::vector<StoredTile> field{ shared, { .mKey = makeKey(9), .mMesh = made } };
    const std::vector<StoredPlace> places{
        { .mKey = makeKey(100), .mTiles = { makeKey(3), makeKey(5) } },
        { .mKey = ContentStore::Key{}, .mTiles = {} },
        { .mKey = makeKey(101), .mTiles = { makeKey(5), makeKey(9) } },
    };
    const ContentStore::Key content = makeKey(1000);
    const std::filesystem::path folder = TestingOpenMW::currentTestDirPath() / "navmesh";

    const auto expectPlaces = [&](TileStore& store) {
        std::vector<StoredTile> found;
        const TileMesh* mesh = store.read(makeKey(5), found);
        ASSERT_NE(mesh, nullptr);
        EXPECT_EQ(*mesh, made);
        ASSERT_EQ(found.size(), 2u);
        EXPECT_EQ(found[0].mKey, makeKey(3));
        EXPECT_EQ(found[0].mMesh, TileMesh());
        EXPECT_EQ(found[1].mKey, makeKey(5));

        mesh = store.read(makeKey(9), found);
        ASSERT_NE(mesh, nullptr);
        EXPECT_EQ(mesh, &found[1].mMesh);
        EXPECT_EQ(found[0].mKey, makeKey(5));

        EXPECT_EQ(store.read(makeKey(4), found), nullptr);
        EXPECT_TRUE(found.empty());
    };
    {
        TileStore store(folder);
        EXPECT_FALSE(store.holdsPlace(makeKey(100)));
        store.writePlace(makeKey(100), room);
        store.writePlace(makeKey(101), field);
        store.flush();
        EXPECT_TRUE(store.holdsPlace(makeKey(100)));
        EXPECT_EQ(readTile(store, makeKey(5)), std::nullopt) << "no index says where it is";
        store.writeIndex(content, places);
        expectPlaces(store);
    }

    TileStore store(folder);
    EXPECT_FALSE(store.readIndex(makeKey(1001))) << "another content";
    EXPECT_EQ(readTile(store, makeKey(5)), std::nullopt);
    ASSERT_TRUE(store.readIndex(content));
    expectPlaces(store);
}

/// **A place whose file is gone, spoilt or without the tile is a miss, and its tile is then play's own**, read from a
/// file of its own once it is built.
TEST(DetourNavigatorTileStoreTest, aPlaceThatDoesNotReadLeavesItsTilesToPlay) {
    const TileMesh made = buildOf(TileInput{});
    const ContentStore::Key content = makeKey(1000);
    const ContentStore::Key place = makeKey(100);
    const std::vector<StoredPlace> places{ { .mKey = place, .mTiles = { makeKey(3) } } };

    // A place that reads and does not hold what the index says it holds, and one cut short of its last block.
    const std::uint64_t one = 1;
    const std::array<std::uint64_t, 4> cut{ one, 3, 0, 64 };
    std::vector<std::vector<std::byte>> payloads = makeSpoiltPayloads();
    const std::span<const std::byte> cutBytes = std::as_bytes(std::span(cut));
    payloads.push_back(Misc::compress(std::vector<std::byte>(cutBytes.begin(), cutBytes.end())));
    payloads.emplace_back();
    for (std::size_t i = 0; i < payloads.size(); ++i) {
        SCOPED_TRACE(i);
        const std::filesystem::path folder = TestingOpenMW::currentTestDirPath() / ("place" + std::to_string(i));
        const bool isGone = payloads[i].empty();
        if (!isGone) {
            writeRaw(folder, place, sPlaceKind, payloads[i]);
        }
        {
            TileStore store(folder);
            store.writeIndex(content, places);
            EXPECT_EQ(readTile(store, makeKey(3)), std::nullopt);
            store.write(makeKey(3), made);
            store.flush();
            EXPECT_EQ(readTile(store, makeKey(3)), made);
        }
        EXPECT_FALSE(holdsRaw(folder, place, sPlaceKind));
    }

    const std::filesystem::path folder = TestingOpenMW::currentTestDirPath() / "other";
    TileStore store(folder);
    store.writePlace(place, std::vector<StoredTile>{ { .mKey = makeKey(4), .mMesh = made } });
    store.writeIndex(content, places);
    store.flush();
    std::vector<StoredTile> found;
    EXPECT_EQ(store.read(makeKey(3), found), nullptr);
    EXPECT_TRUE(found.empty()) << "nothing of a place that was no answer";
}

/// **An index that does not read says the content is not prepared**, so it is prepared again: one cut short, one whose
/// tiles are out of order, and one that names a place there is not.
TEST(DetourNavigatorTileStoreTest, anIndexThatDoesNotReadIsDiscarded) {
    // The counts of places and tiles, a place, two tiles, and which place each is in.
    const auto makeIndex = [](const std::uint64_t second, const std::uint32_t place) {
        const std::array<std::uint64_t, 8> words{ 1, 2, 100, 0, 5, 0, second, 0 };
        const std::array<std::uint32_t, 2> numbers{ 0, place };
        std::vector<std::byte> bytes;
        const std::span<const std::byte> first = std::as_bytes(std::span(words));
        const std::span<const std::byte> last = std::as_bytes(std::span(numbers));
        bytes.insert(bytes.end(), first.begin(), first.end());
        bytes.insert(bytes.end(), last.begin(), last.end());
        return bytes;
    };
    std::vector<std::byte> cut = makeIndex(9, 0);
    cut.pop_back();
    std::vector<std::byte> longer = makeIndex(9, 0);
    longer.push_back(std::byte{ 0 });

    const struct {
        const char* mName = nullptr;
        std::vector<std::byte> mPayload;
        bool mReads = false;
    } cases[] = {
        { "whole", makeIndex(9, 0), true },
        { "cut", cut, false },
        { "longer", longer, false },
        { "a tile twice", makeIndex(5, 0), false },
        { "out of order", makeIndex(4, 0), false },
        { "no such place", makeIndex(9, 1), false },
    };

    const ContentStore::Key content = makeKey(1000);
    for (const auto& [name, payload, reads] : cases) {
        SCOPED_TRACE(name);
        const std::filesystem::path folder = TestingOpenMW::currentTestDirPath() / name;
        writeRaw(folder, content, sIndexKind, payload);
        {
            TileStore store(folder);
            EXPECT_EQ(store.readIndex(content), reads);
        }
        EXPECT_EQ(holdsRaw(folder, content, sIndexKind), reads);
    }
}

/// Land bumpy inside a polygon, as the game's is: a height each 128 units, up to 70 apart.
TileGeometry gatherBumps(const Settings& settings) {
    constexpr std::size_t side = 65;
    std::vector<float> heights;
    heights.reserve(side * side);
    for (std::size_t i = 0; i < side * side; ++i) {
        heights.push_back(static_cast<float>(i * i % 71));
    }
    Scene scene(settings.mRecast, settings.mMinUpdateInterval);
    scene.edit().addHeights(osg::Vec2i(0, 0), 8192, HeightfieldSurface{ .mHeights = heights.data(), .mSize = side });
    return gatherTile(scene);
}

/// **The version holds what makes a tile and its key**: a tile made from a fixed input, and the key of that
/// input, digested beside `TileStore::sVersion`. A change to the key's layout, the gathering, the collision,
/// a stage or Recast that moves either fails here until the version moves, and the stored tiles of the version
/// before are then never read.
TEST(DetourNavigatorTileVersionTest, theTileVersionRecordsWhatMakesATileAndItsKey) {
    const TileInput input;
    const TileMesh made = buildOf(input);
    const ContentStore::Key key = keyOf(input);
    ContentStore::Digest digest("guard", 0);
    digest.add(made.getBytes());
    const BuildSettings& settings = input.mSettings.mRecast;
    const TileMesh bumps
        = Tests::build(gatherBumps(input.mSettings), toVoxels(input.mAgentBounds, settings).value(), settings);
    ContentStore::Digest bumpsDigest("guard", 0);
    bumpsDigest.add(bumps.getBytes());

    constexpr std::uint32_t recordedVersion = 7;
    constexpr std::uint64_t recordedBumps = 0xd8a99304c8c68acb;
    constexpr std::uint64_t recordedTile = 0xa34fdb5e7df11254;
    constexpr std::uint64_t recordedKey = 0x21320cef6a78c471;
    EXPECT_EQ(TileStore::sVersion, recordedVersion) << "a version raised without its digests recorded again";
    EXPECT_EQ(digest.getKey().mHash[0], recordedTile)
        << "the tile moved under version " << TileStore::sVersion << ", 0x" << std::hex << digest.getKey().mHash[0];
    EXPECT_EQ(bumpsDigest.getKey().mHash[0], recordedBumps)
        << "the bumpy tile moved under version " << TileStore::sVersion << ", 0x" << std::hex
        << bumpsDigest.getKey().mHash[0];
    EXPECT_EQ(key.mHash[0], recordedKey) << "the key moved under version " << TileStore::sVersion << ", 0x" << std::hex
                                         << key.mHash[0];
}
} // namespace
} // namespace Nav
