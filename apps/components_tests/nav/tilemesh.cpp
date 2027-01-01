#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <optional>
#include <random>
#include <utility>
#include <vector>

#include <gtest/gtest.h>

#include <glm/vec3.hpp>

#include <components/common/bytes/bytebuffer.hpp>
#include <components/common/language/result.hpp>
#include <components/nav/graph/graphsearch.hpp>
#include <components/nav/graph/graphtile.hpp>
#include <components/nav/graph/searchfilter.hpp>
#include <components/nav/graph/tilegraph.hpp>
#include <components/nav/tile/builderror.hpp>
#include <components/nav/tile/buildsettings.hpp>
#include <components/nav/tile/makegraphtile.hpp>
#include <components/nav/tile/settingsutils.hpp>
#include <components/nav/tile/tilegeometry.hpp>
#include <components/nav/tile/tilemesh.hpp>
#include <components/nav/tile/tileposition.hpp>
#include <components/nav/types/areatype.hpp>
#include <components/nav/types/flags.hpp>
#include <components/nav/types/link.hpp>
#include <components/nav/types/voxelcorner.hpp>

#include "voxelscene.hpp"

namespace Nav::Tests {
namespace {
constexpr std::size_t sHeaderSize = 24;

/// Two squares of 10 by 10 voxels side by side, the right one water that reaches the tile's right border.
struct Parts {
    std::vector<std::array<std::uint8_t, 2>> mDetailMeshes{ { 0, 2 }, { 1, 2 } };
    std::vector<float> mDetailVertices{ 24.6f, 1, 1 };
    std::vector<VoxelCorner> mVertices{ { .mColumn = 108 }, { .mColumn = 118 }, { .mColumn = 118, .mRow = 10 },
        { .mColumn = 108, .mRow = 10 }, { .mColumn = 128 }, { .mColumn = 128, .mRow = 10 } };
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

constexpr std::size_t sDetailVertices = sHeaderSize;
constexpr std::size_t sVertices = sDetailVertices + 3 * 4;
constexpr std::size_t sPolygons = sVertices + 6 * sizeof(VoxelCorner);
constexpr std::size_t sDetailMeshes = sPolygons + 24 * 2;
constexpr std::size_t sAreas = sDetailMeshes + 2 * 2;
constexpr std::size_t sDetailTriangles = sAreas + 2;
constexpr std::size_t sSize = sDetailTriangles + 16;

ByteBuffer copyBytes(const TileMesh& mesh) {
    const auto bytes = mesh.getBytes();
    return ByteBuffer(bytes.begin(), bytes.end());
}

template <class T>
ByteBuffer withValue(const std::size_t at, const T value) {
    ByteBuffer bytes = copyBytes(TileMesh(Parts().view()));
    std::memcpy(bytes.data() + at, &value, sizeof(value));
    return bytes;
}

TEST(NavTileMeshTest, aBlockGivesBackWhatItWasMadeOf) {
    const Parts parts;
    TileMeshView source = parts.view();
    source.mDetailOffset = -std::numeric_limits<float>::epsilon();
    const TileMesh mesh(source);
    EXPECT_EQ(mesh.getBytes().size(), sSize);
    EXPECT_FALSE(mesh.isEmpty());
    EXPECT_EQ(mesh.getPolygonCount(), 2u);
    const auto borrowed = TileBlock::parse(mesh.getBytes());
    ASSERT_TRUE(borrowed.has_value());
    EXPECT_EQ(borrowed->getBytes().data(), mesh.getBytes().data());
    ByteBuffer shifted(sSize + 1);
    std::memcpy(shifted.data() + 1, mesh.getBytes().data(), sSize);
    EXPECT_FALSE(TileBlock::parse(std::span(shifted).subspan(1)).has_value());
    const std::optional<TileMesh> parsed = TileMesh::parse(copyBytes(mesh));
    ASSERT_TRUE(parsed.has_value());
    EXPECT_EQ(*parsed, mesh);
    const TileMeshView view = parsed->view();
    EXPECT_EQ(view.mMinHeight, 1.0f);
    EXPECT_EQ(view.mMaxHeight, 3.0f);
    EXPECT_EQ(view.mDetailOffset, source.mDetailOffset);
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
        ByteBuffer bytes = copyBytes(TileMesh(Parts().view()));
        bytes.resize(size, std::byte{ 0 });
        EXPECT_FALSE(TileMesh::parse(std::move(bytes)).has_value()) << size;
    }
    const float none = std::numeric_limits<float>::quiet_NaN();
    EXPECT_FALSE(TileMesh::parse(withValue(0, none)).has_value()) << "the least height";
    EXPECT_FALSE(TileMesh::parse(withValue(4, none)).has_value()) << "the greatest height";
    EXPECT_FALSE(TileMesh::parse(withValue(4, 0.5f)).has_value()) << "under the least";
    EXPECT_FALSE(TileMesh::parse(withValue(8, none)).has_value()) << "the border offset";
    for (std::size_t count = 12; count < 16; count += 2) {
        EXPECT_FALSE(TileMesh::parse(withValue<std::uint16_t>(count, 0)).has_value()) << count;
        EXPECT_FALSE(TileMesh::parse(withValue<std::uint16_t>(count, 0xffff)).has_value()) << count;
    }
    for (std::size_t count = 16; count < sHeaderSize; count += 4) {
        EXPECT_FALSE(TileMesh::parse(withValue<std::uint32_t>(count, 0)).has_value()) << count;
        EXPECT_FALSE(TileMesh::parse(withValue<std::uint32_t>(count, 0xffffffff)).has_value()) << count;
    }
    EXPECT_FALSE(TileMesh::parse(withValue<std::uint8_t>(sDetailMeshes, 1)).has_value()) << "past the vertices";
    EXPECT_FALSE(TileMesh::parse(withValue<std::uint8_t>(sDetailMeshes + 1, 5)).has_value()) << "past the triangles";
    ByteBuffer unused = withValue<std::uint8_t>(sDetailMeshes + 2, 0);
    unused[sDetailTriangles + 10] = std::byte{ 2 };
    unused[sDetailTriangles + 14] = std::byte{ 3 };
    EXPECT_FALSE(TileMesh::parse(std::move(unused)).has_value()) << "unused vertex";
    EXPECT_FALSE(TileMesh::parse(withValue<std::uint8_t>(sDetailMeshes + 3, 1)).has_value()) << "unused triangle";
    EXPECT_FALSE(TileMesh::parse(withValue(sDetailVertices, none)).has_value());
    EXPECT_FALSE(TileMesh::parse(withValue<std::uint16_t>(sPolygons, 6)).has_value()) << "past the vertices";
    EXPECT_FALSE(TileMesh::parse(withValue<std::uint16_t>(sPolygons + 4, 0xffff)).has_value()) << "two corners";
    EXPECT_FALSE(TileMesh::parse(withValue<std::uint16_t>(sPolygons + 10, 1)).has_value()) << "a corner after the last";
    EXPECT_FALSE(TileMesh::parse(withValue<std::uint16_t>(sPolygons + 14, 2)).has_value()) << "past the polygons";
    EXPECT_FALSE(TileMesh::parse(withValue<std::uint16_t>(sPolygons + 14, 0x8004)).has_value()) << "a fifth side";
    EXPECT_FALSE(TileMesh::parse(withValue<std::uint8_t>(sAreas, 0)).has_value());
    EXPECT_FALSE(TileMesh::parse(withValue<std::uint8_t>(sAreas, 4)).has_value());
    EXPECT_FALSE(TileMesh::parse(withValue<std::uint8_t>(sDetailTriangles, 4)).has_value()) << "past its vertices";

    // Four corners leave 252 other vertices addressable by a byte. Move one more from the first polygon.
    Parts full;
    full.mDetailMeshes = { { 1, 2 }, { 252, 2 } };
    full.mDetailVertices.resize(253 * 3);
    full.mDetailTriangles[14] = 255;
    ByteBuffer bytes = copyBytes(TileMesh(full.view()));
    ASSERT_TRUE(TileMesh::parse(bytes).has_value());
    constexpr std::size_t counts = sDetailMeshes + 252 * 3 * sizeof(float);
    bytes[counts] = std::byte{ 0 };
    bytes[counts + 2] = std::byte{ 253 };
    EXPECT_FALSE(TileMesh::parse(std::move(bytes)).has_value());
}

/// A graph of `tile` alone.
TileGraph makeGraph(Result<GraphTile, BuildError> tile) {
    TileGraph graph({ .mTileSide = getTileSize(makeGameSettings()), .mTilesMost = 1, .mPolygonsMost = 4096 });
    graph.add(std::move(tile.value()));
    return graph;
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
        ByteBuffer bytes = copyBytes(mesh);
        for (std::size_t j = 0; j <= i % 3; ++j) {
            bytes[random() % bytes.size()] = static_cast<std::byte>(random());
        }
        const std::optional<TileMesh> parsed = TileMesh::parse(std::move(bytes));
        if (!parsed.has_value()) {
            ++refused;
            continue;
        }
        const TileGraph graph = makeGraph(makeGraphTile(TileBlock(*parsed), {}, sPerson, TilePosition(0, 0), settings));
        const GraphSearch search(graph, 16);
        ++built;
        search.findNearest(glm::vec3(12, 0, 12), glm::vec3(12, 1e30f, 12), SearchFilter(Flag_walk));
    }
    EXPECT_GT(refused, 1000u);
    EXPECT_GT(built, 1000u);
    EXPECT_EQ(refused + built, 20000u);
}

/// **A polygon that could not be cut into triangles is still found**, by its outline: here the left square, asked for
/// from beside it and from over it.
TEST(NavGraphTileTest, aPolygonWithNoDetailTrianglesIsFoundByItsOutline) {
    Parts parts;
    parts.mDetailMeshes[0][1] = 0;
    parts.mDetailTriangles.erase(parts.mDetailTriangles.begin(), parts.mDetailTriangles.begin() + 8);
    const auto tile
        = makeGraphTile(TileBlock(TileMesh(parts.view())), {}, sPerson, TilePosition(0, 0), makeGameSettings());
    ASSERT_TRUE(tile.isOk());

    // From x 21.6 to 23.6 and z 0 to 2, at a height of 1.
    const PlaceOnPolygon beside = tile.value().getNearestOn(0, glm::vec3(20, 5, 0.5f));
    EXPECT_FALSE(beside.mIsOver);
    EXPECT_NEAR(beside.mPlace.x, 21.6f, 1e-5f);
    EXPECT_NEAR(beside.mPlace.y, 1, 1e-5f);
    EXPECT_NEAR(beside.mPlace.z, 0.5f, 1e-5f);

    const PlaceOnPolygon over = tile.value().getNearestOn(0, glm::vec3(22, 5, 1));
    EXPECT_TRUE(over.mIsOver);
    EXPECT_NEAR(over.mPlace.x, 22, 1e-5f);
    EXPECT_NEAR(over.mPlace.y, 1, 1e-5f);
    EXPECT_NEAR(over.mPlace.z, 1, 1e-5f);
}

/// The ground is at the height of 1, where the tile's box begins, which ends at 3: a place under all of it is brought
/// into the box by nothing.
TEST(NavGraphTileTest, aPlaceOutOfATilesBoxIsOnWhatItReachesAlone) {
    Parts parts;
    const auto made
        = makeGraphTile(TileBlock(TileMesh(parts.view())), {}, sPerson, TilePosition(0, 0), makeGameSettings());
    ASSERT_TRUE(made.isOk());
    const auto isFound = [&](const glm::vec3& place, const glm::vec3& reach) {
        return made.value().findNearest(place, reach, Flag_walk, std::numeric_limits<float>::max()).has_value();
    };
    // The left square, from x 21.6 to 23.6 and z 0 to 2.
    EXPECT_TRUE(isFound(glm::vec3(22, -3, 1), glm::vec3(1, 5, 1)));
    EXPECT_FALSE(isFound(glm::vec3(22, -5, 1), glm::vec3(1, 5, 1)));
    EXPECT_TRUE(isFound(glm::vec3(22, 5, 1), glm::vec3(1, 5, 1)));
    EXPECT_FALSE(isFound(glm::vec3(22, 7, 1), glm::vec3(1, 5, 1)));
    EXPECT_TRUE(isFound(glm::vec3(22, 1, -3), glm::vec3(1, 5, 5)));
    EXPECT_FALSE(isFound(glm::vec3(22, 1, -6), glm::vec3(1, 5, 5)));
}

TEST(NavGraphTileTest, aTileStandsAtItsPlaceAndSharesItsBorderToTheBit) {
    const BuildSettings settings = makeGameSettings();
    const TileMesh mesh(Parts().view());
    // Far out, where a float no longer holds a tile's side times its number exactly.
    for (const std::int32_t x : { 0, -7, 231 }) {
        const auto left = makeGraphTile(TileBlock(mesh), {}, sPerson, TilePosition(x, 5), settings);
        const auto right = makeGraphTile(TileBlock(mesh), {}, sPerson, TilePosition(x + 1, 5), settings);
        ASSERT_TRUE(left.isOk());
        ASSERT_TRUE(right.isOk());
        const GraphTile& tile = left.value();
        EXPECT_EQ(tile.getPlace(), TilePosition(x, 5));
        EXPECT_EQ(tile.getPolygons().size(), 2u);
        EXPECT_FLOAT_EQ(tile.getMin().x, static_cast<float>(x) * 25.6f);
        EXPECT_FLOAT_EQ(tile.getMin().y, 1.0f);
        EXPECT_FLOAT_EQ(tile.getMax().y, 3.0f);
        EXPECT_FLOAT_EQ(tile.getMin().z, 128.0f);
        EXPECT_EQ(tile.getMax().x, right.value().getMin().x);
        // The radius of 7 voxels and the outline's error of 1.3.
        EXPECT_FLOAT_EQ(tile.getLinkReach(), 1.66f);
        EXPECT_FLOAT_EQ(tile.getClimb(), 1.0f);
    }
}

TEST(NavGraphTileTest, theCroppedBorderRoundsBeforePlacingTheDetailBox) {
    Parts parts;
    parts.mVertices[0].mColumn = 4;
    parts.mVertices[3].mColumn = 4;
    TileMeshView view = parts.view();
    const auto found = [&](const float offset) {
        view.mDetailOffset = offset;
        const auto made
            = makeGraphTile(TileBlock(TileMesh(view)), {}, sPerson, TilePosition(-1, 0), makeGameSettings());
        const glm::vec3 place(-25.6f + 0.5f, 1.2f, 1.0f);
        return made.value().findNearest(place, glm::vec3(0.0f), Flag_walk, std::numeric_limits<float>::max());
    };
    // The search ends in cell 3. Placing 4 * 0.2f at -25.6f and subtracting that origin gives
    // 3.999996 cells. The border's rounding before the translation puts it in cell 4.
    EXPECT_TRUE(found(0.0f).has_value());
    EXPECT_FALSE(found(0x1p-22f).has_value());
}

TEST(NavGraphTileTest, aPolygonIsFlaggedByItsAreaAndItsDetailMovedWithTheTile) {
    const auto made
        = makeGraphTile(TileBlock(TileMesh(Parts().view())), {}, sPerson, TilePosition(1, -2), makeGameSettings());
    ASSERT_TRUE(made.isOk());
    const GraphTile& tile = made.value();
    EXPECT_EQ(tile.getPolygons()[0].mFlags, Flag_walk);
    EXPECT_EQ(tile.getPolygons()[0].mArea, AreaType_ground);
    EXPECT_EQ(tile.getPolygons()[1].mFlags, Flag_swim);
    EXPECT_EQ(tile.getPolygons()[1].mArea, AreaType_water);

    // The second triangle of the water ends at the one vertex that is no polygon's corner.
    ASSERT_EQ(tile.getTriangles(1).size(), 2u);
    const glm::vec3& added = tile.getCorner(1, tile.getTriangles(1)[1], 2);
    EXPECT_FLOAT_EQ(added.x, 25.6f + 24.6f);
    EXPECT_FLOAT_EQ(added.y, 1.0f);
    EXPECT_FLOAT_EQ(added.z, -51.2f + 1.0f);
}

/// The tree counts in cells on every axis, so voxels four times as tall as wide take it four times as far.
TEST(NavGraphTileTest, aPolygonIsFoundHoweverHighItLies) {
    BuildSettings settings = makeGameSettings();
    settings.mCellHeight = 4 * settings.mCellSize;
    Parts parts;
    for (VoxelCorner& corner : parts.mVertices) {
        corner.mHeight = 5000000;
    }
    const auto made = makeGraphTile(TileBlock(TileMesh(parts.view())), {}, sPerson, TilePosition(0, 0), settings);
    ASSERT_TRUE(made.isOk());
    const float height = made.value().getCorner(made.value().getPolygons()[0], 0).y;
    EXPECT_NEAR(height, 4e6f, 1);
    const auto isFound = [&](const float at) {
        return made.value()
            .findNearest(glm::vec3(22, at, 1), glm::vec3(1, 5, 1), Flag_walk, std::numeric_limits<float>::max())
            .has_value();
    };
    EXPECT_TRUE(isFound(height));
    EXPECT_FALSE(isFound(height + 20));
}

/// The ground ends at 21.6. Each start is as far past it as the walker's radius and the outline's error of 1.3 voxels
/// reach, or a hundredth further.
TEST(NavGraphTileTest, aLinkAtTheFootOfAWallIsJoinedForAWalkerOfAnySize) {
    const BuildSettings settings = makeGameSettings();
    Parts parts;
    parts.mAreas = { AreaType_ground };
    parts.mDetailMeshes = { { 0, 2 } };
    parts.mDetailVertices.clear();
    parts.mVertices.resize(4);
    for (VoxelCorner& corner : parts.mVertices) {
        corner.mColumn -= 10;
    }
    parts.mPolygons.resize(12);
    parts.mPolygons[7] = 0xffff;
    parts.mDetailTriangles.resize(8);
    const TileMesh mesh(parts.view());
    for (const std::int32_t radius : { 4, 7, 10 }) {
        SCOPED_TRACE(radius);
        const float reach = (static_cast<float>(radius) + 1.3f) * 0.2f;
        const auto at = [&](const float x) { return fromNavMeshCoordinates(settings, glm::vec3(x, 1.2f, 1)); };
        TileGeometry geometry;
        geometry.mLinks = { { .mStart = at(21.6f + reach - 0.01f), .mEnd = at(20), .mArea = AreaType_door },
            { .mStart = at(21.6f + reach + 0.01f), .mEnd = at(20), .mArea = AreaType_door } };
        AgentVoxels size = sPerson;
        size.mRadius = radius;
        auto made = makeGraphTile(TileBlock(mesh), geometry, size, TilePosition(0, 0), settings);
        ASSERT_TRUE(made.isOk());
        TileGraph graph({ .mTileSide = 25.6f, .mTilesMost = 1, .mPolygonsMost = 16 });
        const GraphTile& tile = *graph.getTile(graph.add(std::move(made.value())));
        ASSERT_EQ(tile.getConnections().size(), 2u);
        EXPECT_NE(tile.getPolygons()[1].mFirstLink, sNoLink);
        EXPECT_EQ(tile.getPolygons()[2].mFirstLink, sNoLink);
    }
}

TEST(NavGraphTileTest, aLinkIsHeldByTheTileItStartsIn) {
    Parts parts;
    parts.mVertices.push_back({ .mHeight = 30 });
    const TileMesh mesh(parts.view());
    const BuildSettings settings = makeGameSettings();
    // A tile is 25.6 to a side in the mesh's units.
    const auto at
        = [&](const float x, const float height) { return fromNavMeshCoordinates(settings, glm::vec3(x, height, 1)); };
    const Link inside{ .mStart = at(22, 1), .mEnd = at(40, 1), .mArea = AreaType_door };
    const Link outside{ .mStart = at(40, 1), .mEnd = at(22, 1), .mArea = AreaType_door };
    // The extra sample is at 1 and the corners at 1 + 0.2. A step reaches 2.2. The unused vertex adds no height.
    const Link atStep{ .mStart = at(23, 2.125f), .mEnd = at(40, 1), .mArea = AreaType_door };
    const Link above{ .mStart = at(22, 2.5f), .mEnd = at(40, 1), .mArea = AreaType_door };
    TileGeometry geometry;
    geometry.mLinks = { outside, inside, atStep, above };
    const auto made = makeGraphTile(TileBlock(mesh), geometry, sPerson, TilePosition(0, 0), settings);
    ASSERT_TRUE(made.isOk());
    ASSERT_EQ(made.value().getConnections().size(), 2u);
    EXPECT_FLOAT_EQ(made.value().getConnections()[0].mStart.x, 22);
    EXPECT_FLOAT_EQ(made.value().getConnections()[0].mEnd.x, 40);
    EXPECT_EQ(made.value().getConnections()[1].mStart.x, 23);
    ASSERT_EQ(made.value().getPolygons().size(), 4u);
    EXPECT_TRUE(made.value().getPolygons()[2].isConnection());
    EXPECT_EQ(made.value().getPolygons()[2].mFlags, Flag_openDoor);

    // A link takes a polygon's number.
    BuildSettings tight = settings;
    tight.mMaxPolygons = 2;
    EXPECT_TRUE(makeGraphTile(TileBlock(mesh), {}, sPerson, TilePosition(0, 0), tight).isOk());
    const auto refused = makeGraphTile(TileBlock(mesh), geometry, sPerson, TilePosition(0, 0), tight);
    ASSERT_FALSE(refused.isOk());
    EXPECT_EQ(refused.error(), BuildError::TooManyPolygons);
}
} // namespace
} // namespace Nav::Tests
