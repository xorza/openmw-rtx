#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <ios>
#include <list>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include <gtest/gtest.h>

#include <osg/Vec2i>
#include <osg/Vec3f>

#include <apps/openmw/mwclass/creature.hpp>
#include <apps/openmw/mwclass/creaturelevlist.hpp>
#include <apps/openmw/mwclass/static.hpp>
#include <apps/openmw/mwphysics/mtphysics.hpp>
#include <apps/openmw/mwphysics/object.hpp>
#include <apps/openmw/mwphysics/objectcollision.hpp>
#include <apps/openmw/mwworld/cell.hpp>
#include <apps/openmw/mwworld/cellstore.hpp>
#include <apps/openmw/mwworld/esmstore.hpp>
#include <apps/openmw/mwworld/navigatorcontent.hpp>
#include <apps/openmw/mwworld/navmeshcontent.hpp>
#include <apps/openmw/mwworld/navmeshplaces.hpp>
#include <apps/openmw/mwworld/navmeshpreparation.hpp>
#include <apps/openmw/mwworld/ptr.hpp>
#include <apps/openmw_tests/mwphysics/farroom.hpp>
#include <components/contentstore/key.hpp>
#include <components/esm/defs.hpp>
#include <components/esm/esmterrain.hpp>
#include <components/esm/refid.hpp>
#include <components/esm3/cellref.hpp>
#include <components/esm3/esmreader.hpp>
#include <components/esm3/esmwriter.hpp>
#include <components/esm3/loadcell.hpp>
#include <components/esm3/loadcrea.hpp>
#include <components/esm3/loadland.hpp>
#include <components/esm3/loadlevlist.hpp>
#include <components/esm3/loadmisc.hpp>
#include <components/esm3/loadstat.hpp>
#include <components/esm3/readerscache.hpp>
#include <components/esmterrain/storage.hpp>
#include <components/misc/convert.hpp>
#include <components/misc/jobprogress.hpp>
#include <components/nav/scene/scene.hpp>
#include <components/nav/store/placeindex.hpp>
#include <components/nav/store/tilecache.hpp>
#include <components/nav/store/tilekey.hpp>
#include <components/nav/store/tilestore.hpp>
#include <components/nav/tile/agentvoxels.hpp>
#include <components/nav/tile/buildsettings.hpp>
#include <components/nav/tile/tilegeometry.hpp>
#include <components/nav/tile/tileposition.hpp>
#include <components/nav/tile/tilerange.hpp>
#include <components/nav/types/agentbounds.hpp>
#include <components/nav/types/objectid.hpp>
#include <components/resource/bulletshapemanager.hpp>
#include <components/resource/resourcesystem.hpp>
#include <components/settings/values.hpp>
#include <components/testing/util.hpp>
#include <components/vfs/manager.hpp>
#include <components/vfs/pathutil.hpp>

namespace MWWorld {
namespace {
constexpr std::string_view sFloor = "floor";
constexpr std::string_view sBeast = "beast";
constexpr float sCellSide = 8192;

/// A mesh to collide with, of the triangles that go through `vertices` three by three.
std::string makeModel(const std::size_t count, const std::string_view vertices) {
    return "#Ascii Scene\n#Version 161\n#Generator OpenMW 1.0\nosg::Geode {\n UniqueID 1\n Name \"Collision\"\n "
           "NodeMask 0\n"
           " Drawables 1 { osg::Geometry {\n UniqueID 2\n PrimitiveSetList 1 { osg::DrawArrays { UniqueID 3 Mode "
           "TRIANGLES "
           "First 0 Count "
        + std::to_string(count)
        + " } }\n VertexArray TRUE { osg::Vec3Array { UniqueID 4 Binding BIND_PER_VERTEX vector "
        + std::to_string(count) + " { " + std::string(vertices) + " } } }\n } }\n}\n";
}

/// A content of the test's own: a floor of 1,000 units to each side of its reference, a creature whose mesh fills 40 by
/// 40 by 120, and the cells a test makes.
struct NavMeshPreparationTest : testing::Test {
    TestingOpenMW::VFSTestFile mFloor{
        makeModel(6, "-1000 -1000 0 1000 -1000 0 1000 1000 0 -1000 -1000 0 1000 1000 0 -1000 1000 0")
    };
    TestingOpenMW::VFSTestFile mBeast{ makeModel(3, "-20 -20 0 20 -20 0 20 20 120") };
    TestingOpenMW::VFSTestFile mCup{ makeModel(3, "0 0 0 1 0 0 0 1 0") };
    std::unique_ptr<VFS::Manager> mVfs = TestingOpenMW::createTestVFS(
        { { VFS::Path::NormalizedView("meshes/floor.osgt"), &mFloor },
            { VFS::Path::NormalizedView("meshes/beast.osgt"), &mBeast },
            { VFS::Path::NormalizedView("meshes/cup.osgt"), &mCup } }
    );
    Resource::ResourceSystem mResources{ mVfs.get(), 1.0, nullptr };
    Resource::BulletShapeManager mShapes{ mVfs.get(), mResources.getSceneManager(), mResources.getNifFileManager(),
        mResources.getCacheBudget() };
    ESM::ReadersCache mReaders;
    ESMStore mStore;
    Nav::BuildSettings mSettings = makeSettings();
    std::uint32_t mRefCount = 0;
    std::int32_t mFileCount = 0;
    std::list<CellStore> mLoaded;

    NavMeshPreparationTest() {
        MWClass::Static::registerSelf();
        MWClass::Creature::registerSelf();
        MWClass::CreatureLevList::registerSelf();

        ESM::Static floor;
        floor.blank();
        floor.mId = ESM::RefId::stringRefId(sFloor);
        floor.mModel = "floor.osgt";
        mStore.insertStatic(floor);

        ESM::Creature beast;
        beast.blank();
        beast.mId = ESM::RefId::stringRefId(sBeast);
        beast.mModel = "beast.osgt";
        beast.mScale = 1;
        mStore.insertStatic(beast);
    }

    static Nav::BuildSettings makeSettings() {
        Nav::BuildSettings settings;
        settings.mBorderSize = 16;
        settings.mCellHeight = 0.2f;
        settings.mCellSize = 0.2f;
        settings.mDetailSampleDist = 6;
        settings.mDetailSampleMaxError = 1;
        settings.mMaxClimb = 34;
        settings.mMaxSimplificationError = 1.3f;
        settings.mMaxSlope = 49;
        settings.mRecastScaleFactor = 0.029411764705882353f;
        settings.mSwimHeightScale = 0.9f;
        settings.mMaxEdgeLen = 12;
        settings.mMaxVertsPerPoly = 6;
        settings.mRegionMergeArea = 400;
        settings.mRegionMinArea = 64;
        settings.mTileSize = 128;
        settings.mMaxPolygons = 4096;
        return settings;
    }

    ESM::CellRef makeReference(const std::string_view id, const osg::Vec3f& at) {
        ESM::CellRef reference;
        reference.blank();
        reference.mRefNum = ESM::RefNum{ .mIndex = ++mRefCount, .mContentFile = 0 };
        reference.mRefID = ESM::RefId::stringRefId(id);
        reference.mPos.pos[0] = at.x();
        reference.mPos.pos[1] = at.y();
        reference.mPos.pos[2] = at.z();
        return reference;
    }

    struct Placed {
        ESM::CellRef mReference;
        bool mIsDeleted = false;
    };

    /// A cell with its references, as a content file holds them.
    struct Content {
        ESM::Cell mCell;
        std::vector<Placed> mReferences;
    };

    static Content makeInterior(const std::string& name, const std::vector<Placed>& references, const bool hasWater) {
        ESM::Cell cell;
        cell.blank();
        cell.mName = name;
        cell.mData.mFlags = ESM::Cell::Interior | (hasWater ? ESM::Cell::HasWater : 0);
        cell.mWater = 50;
        return { .mCell = cell, .mReferences = references };
    }

    static Content makeExterior(const osg::Vec2i& at, const std::vector<Placed>& references) {
        ESM::Cell cell;
        cell.blank();
        cell.mData.mFlags = ESM::Cell::HasWater;
        cell.mData.mX = at.x();
        cell.mData.mY = at.y();
        return { .mCell = cell, .mReferences = references };
    }

    /// Writes `cells` and `lands` as the next content file, loads it as the game does, and answers where it is.
    std::filesystem::path addContent(
        const std::vector<Content>& cells,
        const std::vector<const ESM::Land*>& lands = {}
    ) {
        const std::filesystem::path path
            = TestingOpenMW::currentTestDirPath() / ("content" + std::to_string(mFileCount) + ".esp");
        {
            ESM::ESMWriter writer;
            writer.setFormatVersion(ESM::DefaultFormatVersion);
            std::ofstream stream(path, std::ios::binary);
            writer.save(stream);
            for (const Content& cell : cells) {
                writer.startRecord(ESM::REC_CELL);
                cell.mCell.save(writer);
                for (const Placed& placed : cell.mReferences) {
                    placed.mReference.save(writer, false, false, placed.mIsDeleted);
                }
                writer.endRecord(ESM::REC_CELL);
            }
            for (const ESM::Land* const land : lands) {
                writer.startRecord(ESM::REC_LAND);
                land->save(writer);
                writer.endRecord(ESM::REC_LAND);
            }
            writer.close();
        }
        const ESM::ReadersCache::BusyItem reader = mReaders.get(static_cast<std::size_t>(mFileCount));
        reader->setIndex(mFileCount);
        reader->open(path);
        while (reader->hasMoreRecs()) {
            const bool isCell = reader->getRecName().toInt() == ESM::REC_CELL;
            reader->getRecHeader();
            if (isCell) {
                mStore.getWritable<ESM::Cell>().load(*reader);
            } else {
                mStore.getWritable<ESM::Land>().load(*reader);
            }
        }
        ++mFileCount;
        return path;
    }

    /// A room of `references`, loaded.
    CellStore& loadRoom(const std::vector<Placed>& references, const bool hasWater = false) {
        const std::string name = "loaded room " + std::to_string(mFileCount);
        addContent({ makeInterior(name, references, hasWater) });
        CellStore& cell = mLoaded.emplace_back(Cell(*mStore.get<ESM::Cell>().find(name)), mStore, mReaders);
        cell.load();
        return cell;
    }

    /// Prepares all of `store` into `tiles`, and answers how many places it built.
    std::uint64_t prepare(const ESMStore& store, Nav::TileStore& tiles, const ContentStore::Key& content) {
        const std::uint64_t before = tiles.getStats().mWritten;
        NavMeshPreparation preparation(
            { .mStore = store,
                .mReaders = mReaders,
                .mResources = mResources,
                .mSettings = mSettings,
                .mTiles = tiles,
                .mPlaces = collectNavMeshPlaces(store) }
        );
        std::uint32_t made = 0;
        for (Misc::JobProgress progress{ .mMade = 0, .mCount = 1 }; !progress.isDone();) {
            progress = preparation.await(std::chrono::milliseconds(1));
            EXPECT_GE(progress.mMade, made);
            made = progress.mMade;
        }
        const std::uint64_t built = tiles.getStats().mWritten - before;
        preparation.finish(content);
        tiles.flush();
        return built;
    }

    static std::filesystem::path getFolder(const std::string_view name) {
        return TestingOpenMW::currentTestDirPath() / name;
    }
};

/// The keys of what stands in `tiles` of `scene`, at `size`.
std::set<ContentStore::Key> getKeys(
    const Nav::Scene& scene,
    const Nav::TileRange& tiles,
    const Nav::AgentVoxels& size,
    const Nav::BuildSettings& settings
) {
    std::set<ContentStore::Key> keys;
    Nav::Scene::GatherBuffers buffers;
    Nav::TileGeometry geometry;
    for (std::int32_t x = tiles.mBegin.x(); x < tiles.mEnd.x(); ++x) {
        for (std::int32_t y = tiles.mBegin.y(); y < tiles.mEnd.y(); ++y) {
            if (scene.gather(Nav::TilePosition(x, y), buffers, geometry) && !geometry.isEmpty()) {
                EXPECT_FALSE(geometry.mHoldsMoved);
                keys.insert(Nav::makeTileKey(Nav::digestGeometry(geometry, settings), size));
            }
        }
    }
    return keys;
}

/// **A cell read ahead of play is the ground the game's own objects make**: each of its references turned, scaled and
/// placed as `MWPhysics::Object` stands it, to the bit, or the tile it keys is one play never asks for.
TEST_F(NavMeshPreparationTest, aCellReadAheadIsTheGroundPlayMakes) {
    ESM::CellRef turned = makeReference(sFloor, osg::Vec3f(100.3f, -200.7f, 30.1f));
    turned.mPos.rot[0] = 0.1f;
    turned.mPos.rot[1] = -0.2f;
    turned.mPos.rot[2] = 1.3f;
    turned.mScale = 1.37f;
    CellStore& cell = loadRoom(
        { { turned }, { makeReference(sFloor, osg::Vec3f(2000, 0, 0)) }, { makeReference(sBeast, {}) } }, true
    );

    Nav::Scene ahead(mSettings, std::chrono::nanoseconds::zero());
    {
        Nav::SceneEdit edit = ahead.edit();
        addNavigatorCell(edit, cell, nullptr, mShapes, *mVfs);
    }

    MWPhysics::Testing::FarRoom room;
    MWPhysics::PhysicsTaskScheduler scheduler(1.0f / 60.0f, &room.getWorld());
    std::list<MWPhysics::Object> objects;
    Nav::Scene played(mSettings, std::chrono::nanoseconds::zero());
    {
        Nav::SceneEdit edit = played.edit();
        addNavigatorGround(edit, *cell.getCell(), cell.getWaterLevel(), nullptr);
        cell.forEach([&](const Ptr& ptr) {
            const std::optional<MWPhysics::ObjectCollision> collision
                = MWPhysics::loadObjectCollision(ptr, getSceneModel(ptr), mShapes, *mVfs);
            if (collision.has_value()) {
                const MWPhysics::Object& object = objects.emplace_back(
                    ptr, collision->mShape, Misc::Convert::makeOsgQuat(ptr.getRefData().getPosition()),
                    collision->mType, &scheduler
                );
                addNavigatorObject(edit, Nav::ObjectId(&object), ptr, object.getShapeInstance(), object.getTransform());
            }
            return true;
        });
    }
    ASSERT_EQ(objects.size(), 2u) << "an actor stands in no mesh";

    const Nav::AgentVoxels size = Nav::toVoxels(getDefaultAgentBounds(), mSettings).value();
    ASSERT_EQ(ahead.getRange(), played.getRange());
    const std::set<ContentStore::Key> keys = getKeys(ahead, ahead.getRange(), size, mSettings);
    EXPECT_GT(keys.size(), 1u);
    EXPECT_EQ(keys, getKeys(played, played.getRange(), size, mSettings));
}

/// What the content deleted stands nowhere, and a reference whose model is gone leaves the others standing.
TEST_F(NavMeshPreparationTest, whatIsDeletedOrMissesItsModelIsLeftOut) {
    ESM::Static ghost;
    ghost.blank();
    ghost.mId = ESM::RefId::stringRefId("ghost");
    ghost.mModel = "ghost.osgt";
    mStore.insertStatic(ghost);

    const Placed floor{ makeReference(sFloor, {}) };
    const auto getKeysOf = [&](const std::vector<Placed>& references) {
        const CellStore& cell = loadRoom(references);
        Nav::Scene scene(mSettings, std::chrono::nanoseconds::zero());
        {
            Nav::SceneEdit edit = scene.edit();
            addNavigatorCell(edit, cell, nullptr, mShapes, *mVfs);
        }
        const Nav::AgentVoxels size = Nav::toVoxels(getDefaultAgentBounds(), mSettings).value();
        return getKeys(scene, scene.getRange(), size, mSettings);
    };
    const std::set<ContentStore::Key> alone = getKeysOf({ floor });
    EXPECT_FALSE(alone.empty());
    EXPECT_EQ(
        getKeysOf({ { makeReference("ghost", {}) }, floor, { makeReference(sFloor, osg::Vec3f(0, 0, 500)), true } }),
        alone
    );
}

/// **A room's sizes are those of who stands in it and of all its lists can bring**: at the reference's scale, through
/// the lists that lists name, once each where they name each other, and past a creature the content has not. The size
/// of outdoors is always among them.
TEST_F(NavMeshPreparationTest, aRoomIsBuiltForWhoeverCanStandInIt) {
    const auto insertBeast = [&](const std::string_view id, const float scale) {
        ESM::Creature beast;
        beast.blank();
        beast.mId = ESM::RefId::stringRefId(id);
        beast.mModel = "beast.osgt";
        beast.mScale = scale;
        mStore.insertStatic(beast);
    };
    insertBeast("ogre", 3);
    insertBeast("giant", 4);
    const auto insertList = [&](const std::string_view id, const std::initializer_list<std::string_view> names) {
        ESM::CreatureLevList list;
        list.blank();
        list.mId = ESM::RefId::stringRefId(id);
        for (const std::string_view name : names) {
            // A level nobody starts at.
            list.mList.push_back({ .mId = ESM::RefId::stringRefId(name), .mLevel = 50 });
        }
        mStore.insertStatic(list);
    };
    insertList("outer", { "missing", "ogre", "inner" });
    insertList("inner", { "giant", "outer" });
    insertList("empty", {});

    // The mesh of 40 by 40 by 120 is half that to each side, by the scale.
    const auto getSize = [&](const float scale) {
        return Nav::toVoxels(
            { .mShapeType = Settings::game().mActorCollisionShapeType, .mHalfExtents = osg::Vec3f(20, 20, 60) * scale },
            mSettings
        )
            .value();
    };
    const Nav::AgentVoxels outdoors = Nav::toVoxels(getDefaultAgentBounds(), mSettings).value();
    const auto getSizes = [&](const std::vector<Placed>& references) {
        return collectAgentSizes(loadRoom(references), mStore, mSettings, mShapes, *mVfs);
    };
    const auto inOrder = [](const std::set<Nav::AgentVoxels>& sizes) {
        return std::vector<Nav::AgentVoxels>(sizes.begin(), sizes.end());
    };

    EXPECT_EQ(getSizes({ { makeReference(sFloor, {}) } }), inOrder({ outdoors }));
    EXPECT_EQ(
        getSizes({ { makeReference(sBeast, {}) }, { makeReference(sBeast, {}) }, { makeReference("ogre", {}), true } }),
        inOrder({ outdoors, getSize(1) })
    );
    EXPECT_EQ(getSizes({ { makeReference("empty", {}) } }), inOrder({ outdoors }));

    ESM::CellRef list = makeReference("outer", {});
    list.mScale = 0.5f;
    EXPECT_EQ(getSizes({ { list } }), inOrder({ outdoors, getSize(1.5f), getSize(2) }));
}

/// **The places are every room, and every outdoor cell with all about it**, once each: a cell's eight neighbours are
/// the sea a shore is swum from.
TEST_F(NavMeshPreparationTest, thePlacesAreTheRoomsAndTheCellsWithThoseAboutThem) {
    EXPECT_TRUE(collectNavMeshPlaces(mStore).empty());
    addContent({ makeExterior({ 0, 0 }, {}), makeExterior({ 1, 0 }, {}), makeInterior("room", {}, false) });

    const std::vector<NavMeshPlace> places = collectNavMeshPlaces(mStore);
    // The room, and four columns of three.
    ASSERT_EQ(places.size(), 1u + 12u);
    ASSERT_TRUE(std::holds_alternative<InteriorPlace>(places[0]));
    EXPECT_EQ(std::get<InteriorPlace>(places[0]).mCell->mName, "room");
    std::set<std::pair<std::int32_t, std::int32_t>> found;
    for (std::size_t i = 1; i < places.size(); ++i) {
        ASSERT_TRUE(std::holds_alternative<ExteriorPlace>(places[i]));
        const osg::Vec2i at = std::get<ExteriorPlace>(places[i]).mCell;
        found.emplace(at.x(), at.y());
        EXPECT_GE(at.x(), -1);
        EXPECT_LE(at.x(), 2);
        EXPECT_GE(at.y(), -1);
        EXPECT_LE(at.y(), 1);
    }
    EXPECT_EQ(found.size(), 12u);
}

/// **What play asks for outdoors is there**: with a cell and the eight about it loaded, every tile in the middle of it,
/// one a neighbour's floor reaches into and one of land among them, is read off the store.
TEST_F(NavMeshPreparationTest, everyTileOfACellIsReadAfterThePreparation) {
    // Voxels twice as wide, so there are a quarter of the tiles to build.
    mSettings.mCellSize = 0.4f;
    ESM::Land hills;
    hills.blank();
    hills.mX = 0;
    hills.mY = 0;
    hills.mFlags = ESM::Land::Flag_HeightsNormals;
    hills.add(ESM::Land::DATA_VHGT);
    addContent(
        { makeExterior({ 0, 0 }, { { makeReference(sFloor, osg::Vec3f(4000, 4000, 100)) } }),
            makeExterior({ 1, 0 }, { { makeReference(sFloor, osg::Vec3f(sCellSide + 200, 3000, 200)) } }) },
        { &hills }
    );

    const ContentStore::Key content{ .mHash = { 1, 2 } };
    Nav::TileStore tiles(getFolder("navmesh"));
    EXPECT_EQ(prepare(mStore, tiles, content), 12u);
    const std::optional<Nav::PlaceIndex> places = tiles.readIndex(content);
    ASSERT_TRUE(places.has_value());

    // As the game loads them, by its own hand over the land.
    std::list<ESM::Cell> made;
    const ESMTerrain::LandObject land(*mStore.get<ESM::Land>().find(0, 0), ESM::Land::DATA_VHGT);
    Nav::Scene scene(mSettings, std::chrono::nanoseconds::zero());
    for (std::int32_t x = -1; x <= 1; ++x) {
        for (std::int32_t y = -1; y <= 1; ++y) {
            const ESM::Cell* record = mStore.get<ESM::Cell>().search(x, y);
            if (record == nullptr) {
                record = &made.emplace_back(makeExterior({ x, y }, {}).mCell);
            }
            CellStore& cell = mLoaded.emplace_back(Cell(*record), mStore, mReaders);
            cell.load();
            Nav::SceneEdit edit = scene.edit();
            const bool hasLand = x == 0 && y == 0;
            addNavigatorCell(edit, cell, hasLand ? land.getData(ESM::Land::DATA_VHGT) : nullptr, mShapes, *mVfs);
        }
    }
    const Nav::AgentVoxels size = Nav::toVoxels(getDefaultAgentBounds(), mSettings).value();
    const std::set<ContentStore::Key> keys
        = getKeys(scene, getTilesCentredIn(osg::Vec2i(0, 0), mSettings), size, mSettings);
    // A cell is 4.7 tiles of 1,740.8 to a side, and the middle of the fifth is the last under it.
    EXPECT_EQ(keys.size(), 25u);
    Resource::CacheBudget budget{ Resource::CacheBudget::sUnbounded };
    Nav::TileCache cache(&tiles, budget, *places);
    for (const ContentStore::Key& key : keys) {
        EXPECT_NE(cache.find(key), nullptr);
    }
}

/// **A content prepared once is only read, one stopped is taken up where it stood, and one that changed builds the
/// places that changed.**
TEST_F(NavMeshPreparationTest, onlyWhatChangedIsBuiltAgain) {
    std::vector<Content> rooms;
    for (std::int32_t i = 0; i < 6; ++i) {
        const osg::Vec3f at(static_cast<float>(i) * 100, 0, 0);
        rooms.push_back(makeInterior("room " + std::to_string(i), { { makeReference(sFloor, at) } }, false));
    }
    addContent(rooms);
    const ContentStore::Key content{ .mHash = { 1, 2 } };
    const ContentStore::Key other{ .mHash = { 3, 4 } };

    Nav::TileStore tiles(getFolder("navmesh"));
    EXPECT_FALSE(tiles.readIndex(content).has_value());
    {
        const NavMeshPreparation stopped(
            { .mStore = mStore,
                .mReaders = mReaders,
                .mResources = mResources,
                .mSettings = mSettings,
                .mTiles = tiles,
                .mPlaces = collectNavMeshPlaces(mStore) }
        );
    }
    tiles.flush();
    EXPECT_FALSE(tiles.readIndex(content).has_value()) << "a preparation that was stopped is no preparation";
    const std::uint64_t stood = tiles.getStats().mWritten;
    EXPECT_EQ(prepare(mStore, tiles, content), 6u - stood);
    EXPECT_TRUE(tiles.readIndex(content).has_value());
    EXPECT_FALSE(tiles.readIndex(other).has_value());

    // Another content of the same rooms and one more.
    addContent({ makeInterior("new", { { makeReference(sFloor, osg::Vec3f(0, 0, 700)) } }, true) });
    EXPECT_EQ(prepare(mStore, tiles, other), 1u);
    EXPECT_TRUE(tiles.readIndex(other).has_value());
    EXPECT_TRUE(tiles.readIndex(content).has_value()) << "the first is still prepared";
}

/// **A place that can't be loaded is left to play, and the others are built**: here land whose file went, which nine
/// places stand on.
TEST_F(NavMeshPreparationTest, aPlaceThatThrowsLeavesTheOthers) {
    ESM::Land hills;
    hills.blank();
    hills.mX = 0;
    hills.mY = 0;
    hills.mFlags = ESM::Land::Flag_HeightsNormals;
    hills.add(ESM::Land::DATA_VHGT);
    const std::filesystem::path gone = addContent({}, { &hills });
    addContent({ makeInterior("room", { { makeReference(sFloor, {}) } }, false) });
    mReaders.clear();
    ASSERT_TRUE(std::filesystem::remove(gone));

    const ContentStore::Key content{ .mHash = { 1, 2 } };
    Nav::TileStore tiles(getFolder("navmesh"));
    ASSERT_EQ(collectNavMeshPlaces(mStore).size(), 10u);
    EXPECT_EQ(prepare(mStore, tiles, content), 1u);
    EXPECT_TRUE(tiles.readIndex(content).has_value());
}

/// A content with nowhere to walk is prepared at once.
TEST_F(NavMeshPreparationTest, aWorldWithNoPlacesIsPreparedAtOnce) {
    const ContentStore::Key content{ .mHash = { 1, 2 } };
    Nav::TileStore tiles(getFolder("navmesh"));
    ASSERT_TRUE(collectNavMeshPlaces(mStore).empty());
    EXPECT_EQ(prepare(mStore, tiles, content), 0u);
    EXPECT_TRUE(tiles.readIndex(content).has_value());
}

/// **The key of a content moves with all the mesh is made of, and with nothing else**: the settings, the size of
/// outdoors, a content file's stamp and their order, and the stamp of a model that is collided with or sized by.
TEST_F(NavMeshPreparationTest, theContentsKeyMovesWithWhatTheMeshIsMadeOf) {
    const std::filesystem::path first = TestingOpenMW::currentTestDirPath() / "first.esm";
    const std::filesystem::path second = TestingOpenMW::currentTestDirPath() / "second.esp";
    std::ofstream(first) << "one";
    std::ofstream(second) << "two";
    const std::vector<std::filesystem::path> files{ first, second };
    const Nav::AgentBounds outdoors = getDefaultAgentBounds();
    const auto makeKey = [&] { return makeNavMeshContentKey(mStore, files, *mVfs, mSettings, outdoors); };
    const ContentStore::Key key = makeKey();
    EXPECT_EQ(makeKey(), key);

    Nav::BuildSettings settings = mSettings;
    settings.mMaxSlope += 1;
    EXPECT_NE(makeNavMeshContentKey(mStore, files, *mVfs, settings, outdoors), key);
    settings = mSettings;
    settings.mSwimHeightScale += 0.1f;
    EXPECT_NE(makeNavMeshContentKey(mStore, files, *mVfs, settings, outdoors), key);
    Nav::AgentBounds larger = outdoors;
    larger.mHalfExtents.z() += 1;
    EXPECT_NE(makeNavMeshContentKey(mStore, files, *mVfs, mSettings, larger), key);
    EXPECT_NE(makeNavMeshContentKey(mStore, std::vector{ second, first }, *mVfs, mSettings, outdoors), key);

    ESM::Miscellaneous cup;
    cup.blank();
    cup.mId = ESM::RefId::stringRefId("cup");
    cup.mModel = "cup.osgt";
    mStore.insertStatic(cup);
    EXPECT_EQ(makeKey(), key) << "nothing collides with a cup";
    ESM::Static stand;
    stand.blank();
    stand.mId = ESM::RefId::stringRefId("stand");
    stand.mModel = "cup.osgt";
    mStore.insertStatic(stand);
    const ContentStore::Key withStand = makeKey();
    EXPECT_NE(withStand, key);

    std::ofstream(second) << "three";
    EXPECT_NE(makeKey(), withStand);
}
} // namespace
} // namespace MWWorld
