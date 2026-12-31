#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <optional>
#include <random>
#include <vector>

#include <gtest/gtest.h>

#include <DetourNavMesh.h>
#include <DetourNavMeshQuery.h>
#include <osg/Vec3f>

#include <components/misc/bytebuffer.hpp>
#include <components/nav/tile/builderror.hpp>
#include <components/nav/tile/buildsettings.hpp>
#include <components/nav/tile/settingsutils.hpp>
#include <components/nav/tile/tilebytes.hpp>
#include <components/nav/tile/tilemesh.hpp>
#include <components/nav/tile/tileposition.hpp>
#include <components/nav/types/areatype.hpp>
#include <components/nav/types/flags.hpp>
#include <components/nav/types/link.hpp>

#include "voxelscene.hpp"

namespace Nav::Tests {
namespace {
constexpr std::size_t sHeaderSize = 24;

/// Two squares of 10 by 10 voxels side by side, the right one water that reaches the tile's right border.
struct Parts {
    std::vector<std::uint32_t> mDetailMeshes{ 0, 4, 0, 2, 4, 5, 2, 2 };
    std::vector<float> mDetailVertices{ 0, 1, 0, 2, 1, 0, 2, 1, 2, 0, 1, 2, 2, 1, 0, 4, 1, 0, 4, 1, 2, 2, 1, 2, 3, 1,
        1 };
    std::vector<std::uint16_t> mVertices{ 108, 0, 0, 118, 0, 0, 118, 0, 10, 108, 0, 10, 128, 0, 0, 128, 0, 10 };
    std::vector<std::uint16_t> mPolygons{ 0, 1, 2, 3, 0xffff, 0xffff, 0xffff, 1, 0xffff, 0xffff, 0xffff, 0xffff, 1, 4,
        5, 2, 0xffff, 0xffff, 0xffff, 0x8002, 0xffff, 0, 0xffff, 0xffff };
    std::vector<std::uint8_t> mAreas{ AreaType_ground, AreaType_water };
    std::vector<std::uint8_t> mDetailTriangles{ 0, 1, 2, 0, 0, 2, 3, 0, 0, 1, 4, 0, 1, 2, 4, 0 };

    TileMeshView view() const {
        return TileMeshView{ .mMinHeight = 1.0f,
            .mMaxHeight = 3.0f,
            .mDetailMeshes = mDetailMeshes,
            .mDetailVertices = mDetailVertices,
            .mVertices = mVertices,
            .mPolygons = mPolygons,
            .mAreas = mAreas,
            .mDetailTriangles = mDetailTriangles };
    }
};

/// Where each array stands in the block `Parts` make: header, detail meshes, detail vertices, vertices, polygons,
/// areas, detail triangles.
constexpr std::size_t sDetailMeshes = sHeaderSize;
constexpr std::size_t sDetailVertices = sDetailMeshes + 8 * 4;
constexpr std::size_t sVertices = sDetailVertices + 27 * 4;
constexpr std::size_t sPolygons = sVertices + 18 * 2;
constexpr std::size_t sAreas = sPolygons + 24 * 2;
constexpr std::size_t sDetailTriangles = sAreas + 2;
constexpr std::size_t sSize = sDetailTriangles + 16;

Misc::ByteBuffer copyBytes(const TileMesh& mesh) {
    const auto bytes = mesh.getBytes();
    return Misc::ByteBuffer(bytes.begin(), bytes.end());
}

template <class T>
Misc::ByteBuffer withValue(const std::size_t at, const T value) {
    Misc::ByteBuffer bytes = copyBytes(TileMesh(Parts().view()));
    std::memcpy(bytes.data() + at, &value, sizeof(value));
    return bytes;
}

TEST(NavTileMeshTest, aBlockGivesBackWhatItWasMadeOf) {
    const Parts parts;
    const TileMesh mesh(parts.view());
    EXPECT_EQ(mesh.getBytes().size(), sSize);
    EXPECT_FALSE(mesh.isEmpty());
    EXPECT_EQ(mesh.getPolygonCount(), 2u);
    const std::optional<TileMesh> parsed = TileMesh::parse(copyBytes(mesh));
    ASSERT_TRUE(parsed.has_value());
    EXPECT_EQ(*parsed, mesh);
    const TileMeshView view = parsed->view();
    EXPECT_EQ(view.mMinHeight, 1.0f);
    EXPECT_EQ(view.mMaxHeight, 3.0f);
    EXPECT_TRUE(std::ranges::equal(view.mDetailMeshes, parts.mDetailMeshes));
    EXPECT_TRUE(std::ranges::equal(view.mDetailVertices, parts.mDetailVertices));
    EXPECT_TRUE(std::ranges::equal(view.mVertices, parts.mVertices));
    EXPECT_TRUE(std::ranges::equal(view.mPolygons, parts.mPolygons));
    EXPECT_TRUE(std::ranges::equal(view.mAreas, parts.mAreas));
    EXPECT_TRUE(std::ranges::equal(view.mDetailTriangles, parts.mDetailTriangles));

    const std::optional<TileMesh> empty = TileMesh::parse(copyBytes(TileMesh()));
    ASSERT_TRUE(empty.has_value());
    EXPECT_TRUE(empty->isEmpty());
    EXPECT_EQ(empty->getBytes().size(), sHeaderSize);
}

TEST(NavTileMeshTest, aBlockWithAValueOutOfPlaceIsRefused) {
    ASSERT_TRUE(TileMesh::parse(withValue<std::uint16_t>(sVertices, 100)).has_value()) << "a value in its place is not";

    EXPECT_FALSE(TileMesh::parse({}).has_value());
    for (const std::size_t size : { sHeaderSize - 1, sHeaderSize, sSize - 1, sSize + 1 }) {
        Misc::ByteBuffer bytes = copyBytes(TileMesh(Parts().view()));
        bytes.resize(size, std::byte{ 0 });
        EXPECT_FALSE(TileMesh::parse(std::move(bytes)).has_value()) << size;
    }
    const float none = std::numeric_limits<float>::quiet_NaN();
    EXPECT_FALSE(TileMesh::parse(withValue(0, none)).has_value()) << "the least height";
    EXPECT_FALSE(TileMesh::parse(withValue(4, none)).has_value()) << "the greatest height";
    EXPECT_FALSE(TileMesh::parse(withValue(4, 0.5f)).has_value()) << "under the least";
    for (std::size_t count = 8; count < sHeaderSize; count += 4) {
        EXPECT_FALSE(TileMesh::parse(withValue<std::uint32_t>(count, 0)).has_value()) << count;
        EXPECT_FALSE(TileMesh::parse(withValue<std::uint32_t>(count, 0xffffffff)).has_value()) << count;
    }
    EXPECT_FALSE(TileMesh::parse(withValue<std::uint32_t>(sDetailMeshes, 6)).has_value()) << "past the vertices";
    EXPECT_FALSE(TileMesh::parse(withValue<std::uint32_t>(sDetailMeshes, 0xffffffff)).has_value());
    EXPECT_FALSE(TileMesh::parse(withValue<std::uint32_t>(sDetailMeshes + 4, 3)).has_value()) << "under the corners";
    EXPECT_FALSE(TileMesh::parse(withValue<std::uint32_t>(sDetailMeshes + 8, 3)).has_value()) << "past the triangles";
    EXPECT_FALSE(TileMesh::parse(withValue<std::uint32_t>(sDetailMeshes + 12, 5)).has_value());
    EXPECT_FALSE(TileMesh::parse(withValue(sDetailVertices, none)).has_value());
    EXPECT_FALSE(TileMesh::parse(withValue<std::uint16_t>(sPolygons, 6)).has_value()) << "past the vertices";
    EXPECT_FALSE(TileMesh::parse(withValue<std::uint16_t>(sPolygons + 4, 0xffff)).has_value()) << "two corners";
    EXPECT_FALSE(TileMesh::parse(withValue<std::uint16_t>(sPolygons + 10, 1)).has_value()) << "a corner after the last";
    EXPECT_FALSE(TileMesh::parse(withValue<std::uint16_t>(sPolygons + 14, 2)).has_value()) << "past the polygons";
    EXPECT_FALSE(TileMesh::parse(withValue<std::uint16_t>(sPolygons + 14, 0x8004)).has_value()) << "a fifth side";
    EXPECT_FALSE(TileMesh::parse(withValue<std::uint8_t>(sAreas, 0)).has_value());
    EXPECT_FALSE(TileMesh::parse(withValue<std::uint8_t>(sAreas, 4)).has_value());
    EXPECT_FALSE(TileMesh::parse(withValue<std::uint8_t>(sDetailTriangles, 4)).has_value()) << "past its vertices";
}

/// Asks a mesh of `tile` alone for the polygon nearest to its middle, at any height.
void findSomePolygon(const TileBytes& tile) {
    dtNavMesh mesh;
    ASSERT_TRUE(dtStatusSucceed(mesh.init(tile.mData.get(), tile.mSize, 0)));
    dtNavMeshQuery query;
    ASSERT_TRUE(dtStatusSucceed(query.init(&mesh, 16)));
    const osg::Vec3f centre(12, 0, 12);
    const osg::Vec3f reach(12, 1e30f, 12);
    const dtQueryFilter filter;
    dtPolyRef polygon = 0;
    osg::Vec3f nearest;
    query.findNearestPoly(centre.ptr(), reach.ptr(), &filter, &polygon, nearest.ptr());
}

/// Whatever a block says, it is refused or safe to build of and to search: under a sanitizer this reads what a fault
/// would.
TEST(NavTileMeshTest, aDamagedBlockIsRefusedOrBuilds) {
    const BuildSettings settings = makeGameSettings();
    VoxelScene scene;
    scene.addFloor({ 10, 118 }, { 10, 118 }, 0);
    scene.addWall({ 40, 60 }, { 40, 60 }, { 0, 30 });
    scene.addWater(3);
    const TileMesh mesh = build(scene);
    ASSERT_GT(mesh.getPolygonCount(), 4u);

    std::mt19937 random(1);
    std::size_t refused = 0;
    std::size_t built = 0;
    for (std::size_t i = 0; i < 20000; ++i) {
        Misc::ByteBuffer bytes = copyBytes(mesh);
        for (std::size_t j = 0; j <= i % 3; ++j) {
            bytes[random() % bytes.size()] = static_cast<std::byte>(random());
        }
        const std::optional<TileMesh> parsed = TileMesh::parse(std::move(bytes));
        if (!parsed.has_value()) {
            ++refused;
            continue;
        }
        const auto tile = makeTileBytes(*parsed, {}, sPerson, TilePosition(0, 0), settings);
        if (tile.isOk()) {
            ++built;
            ASSERT_NO_FATAL_FAILURE(findSomePolygon(tile.value()));
        }
    }
    EXPECT_GT(refused, 1000u);
    EXPECT_GT(built, 1000u);
    EXPECT_EQ(refused + built, 20000u);
}

/// **A polygon Recast could not triangulate is still found**, by its outline: here the left square, asked for from
/// beside it and from over it.
TEST(NavTileBytesTest, aPolygonWithNoDetailTrianglesIsFoundByItsOutline) {
    Parts parts;
    parts.mDetailMeshes[3] = 0;
    const auto bytes = makeTileBytes(TileMesh(parts.view()), {}, sPerson, TilePosition(0, 0), makeGameSettings());
    ASSERT_TRUE(bytes.isOk());
    dtNavMesh mesh;
    ASSERT_TRUE(dtStatusSucceed(mesh.init(bytes.value().mData.get(), bytes.value().mSize, 0)));
    dtNavMeshQuery query;
    ASSERT_TRUE(dtStatusSucceed(query.init(&mesh, 16)));
    const dtPolyRef left = mesh.getPolyRefBase(static_cast<const dtNavMesh&>(mesh).getTile(0));

    // From x 21.6 to 23.6 and z 0 to 2, at a height of 1.
    osg::Vec3f closest;
    bool isOver = true;
    ASSERT_TRUE(dtStatusSucceed(query.closestPointOnPoly(left, osg::Vec3f(20, 5, 0.5f).ptr(), closest.ptr(), &isOver)));
    EXPECT_FALSE(isOver);
    EXPECT_NEAR(closest.x(), 21.6f, 1e-5f);
    EXPECT_NEAR(closest.y(), 1, 1e-5f);
    EXPECT_NEAR(closest.z(), 0.5f, 1e-5f);

    ASSERT_TRUE(dtStatusSucceed(query.closestPointOnPoly(left, osg::Vec3f(22, 5, 1).ptr(), closest.ptr(), &isOver)));
    EXPECT_TRUE(isOver);
    EXPECT_NEAR(closest.x(), 22, 1e-5f);
    EXPECT_NEAR(closest.y(), 1, 1e-5f);
    EXPECT_NEAR(closest.z(), 1, 1e-5f);
}

const dtMeshHeader& headerOf(const TileBytes& bytes) {
    return *reinterpret_cast<const dtMeshHeader*>(bytes.mData.get());
}

TEST(NavTileBytesTest, aTileStandsAtItsPlaceAndSharesItsBorderToTheBit) {
    const BuildSettings settings = makeGameSettings();
    const TileMesh mesh(Parts().view());
    // Far out, where a float no longer holds a tile's side times its number exactly.
    for (const std::int32_t x : { 0, -7, 231 }) {
        const auto left = makeTileBytes(mesh, {}, sPerson, TilePosition(x, 5), settings);
        const auto right = makeTileBytes(mesh, {}, sPerson, TilePosition(x + 1, 5), settings);
        ASSERT_TRUE(left.isOk());
        ASSERT_TRUE(right.isOk());
        const dtMeshHeader& header = headerOf(left.value());
        EXPECT_EQ(header.x, x);
        EXPECT_EQ(header.y, 5);
        EXPECT_EQ(header.polyCount, 2);
        EXPECT_FLOAT_EQ(header.bmin[0], static_cast<float>(x) * 25.6f);
        EXPECT_FLOAT_EQ(header.bmin[1], 1.0f);
        EXPECT_FLOAT_EQ(header.bmax[1], 3.0f);
        EXPECT_FLOAT_EQ(header.bmin[2], 128.0f);
        EXPECT_EQ(header.bmax[0], headerOf(right.value()).bmin[0]);
        EXPECT_FLOAT_EQ(header.walkableRadius, 1.4f);
        EXPECT_FLOAT_EQ(header.walkableHeight, 4.0f);
        EXPECT_FLOAT_EQ(header.walkableClimb, 1.0f);
    }
}

TEST(NavTileBytesTest, aPolygonIsFlaggedByItsAreaAndItsDetailMovedWithTheTile) {
    const auto bytes = makeTileBytes(TileMesh(Parts().view()), {}, sPerson, TilePosition(1, -2), makeGameSettings());
    ASSERT_TRUE(bytes.isOk());
    dtNavMesh mesh;
    ASSERT_TRUE(dtStatusSucceed(mesh.init(bytes.value().mData.get(), bytes.value().mSize, 0)));
    const dtMeshTile& tile = *static_cast<const dtNavMesh&>(mesh).getTile(0);
    EXPECT_EQ(tile.polys[0].flags, Flag_walk);
    EXPECT_EQ(tile.polys[0].getArea(), AreaType_ground);
    EXPECT_EQ(tile.polys[1].flags, Flag_swim);
    EXPECT_EQ(tile.polys[1].getArea(), AreaType_water);
    ASSERT_EQ(tile.header->detailVertCount, 1) << "the one that is no polygon's corner";
    EXPECT_FLOAT_EQ(tile.detailVerts[0], 25.6f + 3.0f);
    EXPECT_FLOAT_EQ(tile.detailVerts[1], 1.0f);
    EXPECT_FLOAT_EQ(tile.detailVerts[2], -51.2f + 1.0f);
}

TEST(NavTileBytesTest, aLinkIsHeldByTheTileItStartsIn) {
    const TileMesh mesh(Parts().view());
    const BuildSettings settings = makeGameSettings();
    // A tile is 25.6 to a side in the mesh's units.
    const auto at = [&](const float x) { return fromNavMeshCoordinates(settings, osg::Vec3f(x, 1, 1)); };
    const Link inside{ .mStart = at(22), .mEnd = at(40), .mArea = AreaType_door };
    const Link outside{ .mStart = at(40), .mEnd = at(22), .mArea = AreaType_door };
    const Link links[] = { outside, inside };
    const auto bytes = makeTileBytes(mesh, links, sPerson, TilePosition(0, 0), settings);
    ASSERT_TRUE(bytes.isOk());
    EXPECT_EQ(headerOf(bytes.value()).offMeshConCount, 1);
    EXPECT_EQ(headerOf(bytes.value()).polyCount, 3);

    // A link takes a polygon's number.
    BuildSettings tight = settings;
    tight.mMaxPolygons = 2;
    EXPECT_TRUE(makeTileBytes(mesh, {}, sPerson, TilePosition(0, 0), tight).isOk());
    const auto refused = makeTileBytes(mesh, links, sPerson, TilePosition(0, 0), tight);
    ASSERT_FALSE(refused.isOk());
    EXPECT_EQ(refused.error(), BuildError::TooManyPolygons);
}
} // namespace
} // namespace Nav::Tests
