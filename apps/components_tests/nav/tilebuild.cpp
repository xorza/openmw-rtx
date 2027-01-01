#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <numbers>
#include <optional>
#include <random>
#include <utility>
#include <vector>

#include <gtest/gtest.h>

#include <glm/geometric.hpp>
#include <glm/vec2.hpp>
#include <glm/vec3.hpp>
#include <osg/Vec3f>

#include <components/convert/convert.hpp>
#include <components/nav/polygons/solidfield.hpp>
#include <components/nav/tile/agentvoxels.hpp>
#include <components/nav/tile/builderror.hpp>
#include <components/nav/tile/buildsettings.hpp>
#include <components/nav/tile/groundbuilder.hpp>
#include <components/nav/tile/makegraphtile.hpp>
#include <components/nav/tile/settingsutils.hpp>
#include <components/nav/tile/tilebuilder.hpp>
#include <components/nav/tile/tilegeometry.hpp>
#include <components/nav/tile/tilemesh.hpp>
#include <components/nav/tile/tileposition.hpp>
#include <components/nav/tile/voxelfield.hpp>
#include <components/nav/types/agentbounds.hpp>
#include <components/nav/types/areatype.hpp>
#include <components/nav/types/flags.hpp>
#include <components/nav/types/voxelcorner.hpp>

#include "voxelscene.hpp"

namespace Nav::Tests {
namespace {
// A person is 7 columns in radius, so a wall takes 7 off the floor beside it. A drop takes 8: the column on its brink
// is shut
// (`openGround`), and the 7 are counted from there.

constexpr Rows sWhole{ 0, 128 };
constexpr Rows sFloor{ 10, 118 };

/// `sFloor` less 8 at either end, squared.
constexpr std::int32_t sFloorOpen = 92 * 92;

TEST(NavTileBuildTest, aFloorIsOpenToARadiusFromItsBrink) {
    VoxelScene scene;
    scene.addFloor(sFloor, sFloor, 0);
    const TileMesh mesh = build(scene);
    const Squares squares(mesh);
    EXPECT_EQ(squares.count(), sFloorOpen);
    EXPECT_EQ(squares.count({ 18, 110 }, { 18, 110 }), sFloorOpen);
    EXPECT_EQ(squares.at(64, 64), std::vector<std::uint8_t>{ AreaType_ground });

    // Cropping 16 columns to 13 leaves (-16 * 0.2f + 3 * 0.2f) + 13 * 0.2f on both axes.
    AgentVoxels wider = sPerson;
    wider.mRadius = 10;
    EXPECT_EQ(mesh.view().mDetailOffset, 0.0f);
    EXPECT_EQ(build(scene, 0, wider).view().mDetailOffset, 0x1p-22f);
}

TEST(NavTileBuildTest, aDoorwayIsOpenByWhatItsWidthLeavesOfTheWalker) {
    struct Case {
        std::int32_t mWidth;
        std::int32_t mOpen;
        std::size_t mParts;
    };

    for (const Case& c : { Case{ 14, 0, 2 }, Case{ 15, 1, 1 }, Case{ 16, 2, 1 }, Case{ 24, 10, 1 } }) {
        VoxelScene scene;
        scene.addFloor(sFloor, sFloor, 0);
        scene.addWall({ 10, 40 }, { 50, 78 }, { 0, 40 });
        scene.addWall({ 40 + c.mWidth, 118 }, { 50, 78 }, { 0, 40 });
        const TileMesh mesh = build(scene);
        EXPECT_EQ(Squares(mesh).count(sWhole, { 64, 65 }), c.mOpen) << c.mWidth;
        EXPECT_EQ(countParts(mesh), c.mParts) << c.mWidth;
    }
}

TEST(NavTileBuildTest, aCeilingShutsAFloorItLeavesNoHeadroom) {
    for (const std::int32_t height : { 19, 20 }) {
        VoxelScene scene;
        scene.addFloor(sFloor, sFloor, 0);
        scene.addWall(sWhole, sWhole, { height, height + 2 });
        // The void beside the floor has no headroom either, and so is a wall to Recast and no brink.
        EXPECT_EQ(Squares(build(scene)).count(), height == 19 ? 0 : 94 * 94);
        const TileMesh lower = build(scene, 0, { .mRadius = 7, .mHeight = 19, .mSwimDepth = 18 });
        EXPECT_EQ(Squares(lower).count(), height == 19 ? 94 * 94 : sFloorOpen);
    }
}

TEST(NavTileBuildTest, aStepJoinsTwoFloorsUpToTheClimb) {
    for (const std::int32_t height : { 5, 6 }) {
        VoxelScene scene;
        scene.addFloor({ 10, 64 }, sFloor, 0);
        scene.addFloor({ 64, 118 }, sFloor, height);
        scene.addWall({ 64, 65 }, sFloor, { 0, height });
        const TileMesh mesh = build(scene);
        const Squares squares(mesh);
        EXPECT_EQ(countParts(mesh), height == 5 ? 1u : 2u);
        // Too high, it is a wall to the floor below and a brink to the one above.
        EXPECT_EQ(squares.count(), height == 5 ? sFloorOpen : (39 + 38) * 92);
        EXPECT_EQ(squares.count({ 57, 72 }, sWhole), height == 5 ? 15 * 92 : 0);
    }
}

TEST(NavTileBuildTest, aSlopeIsWalkedUpToTheSteepestTheGameLetsOne) {
    for (const std::int32_t degrees : { 45, 47 }) {
        VoxelScene scene;
        scene.addSlope(sFloor, sFloor, 0, std::tan(static_cast<float>(degrees) * std::numbers::pi_v<float> / 180.0f));
        EXPECT_EQ(Squares(build(scene)).count(), degrees == 45 ? sFloorOpen : 0) << degrees;
    }
}

TEST(NavTileBuildTest, waterIsSwumInAtAWalkersOwnDepth) {
    struct Case {
        std::int32_t mBed;
        std::int32_t mSwimDepth;
        std::vector<std::uint8_t> mAreas;
        std::size_t mParts;
    };

    // The surface a person swims on is the voxel 18 to 17 under the water, over the whole tile. A bed is waded over
    // where it is no more than a step above that, and walked on under it with 20 of headroom to the 18.
    const Case cases[] = {
        { .mBed = -12, .mSwimDepth = 18, .mAreas = { AreaType_ground }, .mParts = 1 },
        { .mBed = -11, .mSwimDepth = 18, .mAreas = { AreaType_ground }, .mParts = 2 },
        { .mBed = -25, .mSwimDepth = 18, .mAreas = { AreaType_water }, .mParts = 1 },
        { .mBed = -37, .mSwimDepth = 18, .mAreas = { AreaType_water }, .mParts = 1 },
        { .mBed = -38, .mSwimDepth = 18, .mAreas = { AreaType_water, AreaType_ground }, .mParts = 2 },
        { .mBed = -38, .mSwimDepth = 19, .mAreas = { AreaType_water }, .mParts = 1 },
        { .mBed = -11, .mSwimDepth = 17, .mAreas = { AreaType_ground }, .mParts = 1 },
    };
    for (const Case& c : cases) {
        VoxelScene scene;
        scene.addFloor(sFloor, sFloor, c.mBed);
        scene.addWater(0);
        const TileMesh mesh = build(scene, 0, { .mRadius = 7, .mHeight = 20, .mSwimDepth = c.mSwimDepth });
        const Squares squares(mesh);
        std::vector<std::uint8_t> areas = squares.at(64, 64);
        std::ranges::sort(areas);
        EXPECT_EQ(areas, c.mAreas) << c.mBed << " " << c.mSwimDepth;
        EXPECT_EQ(squares.at(2, 2), std::vector<std::uint8_t>{ AreaType_water });
        EXPECT_EQ(countParts(mesh), c.mParts) << c.mBed << " " << c.mSwimDepth;
    }
}

TEST(NavTileBuildTest, waterFarUnderAFloorLeavesTheFloorAsItIs) {
    VoxelScene dry;
    dry.addFloor(sFloor, sFloor, 0);
    VoxelScene wet = dry;
    wet.addWater(-300);
    EXPECT_FALSE(build(dry).isEmpty());
    const Squares squares(build(wet));
    std::vector<std::uint8_t> areas = squares.at(64, 64);
    std::ranges::sort(areas);
    EXPECT_EQ(areas, (std::vector<std::uint8_t>{ AreaType_water, AreaType_ground }));
    EXPECT_EQ(squares.at(17, 64), std::vector<std::uint8_t>{ AreaType_water }) << "the brink where it was";
    EXPECT_EQ(squares.at(18, 64).size(), 2u);
}

constexpr Rows sBeyond{ -20, 148 };

/// **Nothing is under the land**: it has no holes, so a hill over water is the hill it is without.
TEST(NavTileBuildTest, landOverWaterHasGroundAlone) {
    VoxelScene dry;
    dry.addLand(sBeyond, sBeyond, 0, 0.2f);
    VoxelScene wet = dry;
    wet.addWater(-300);
    const TileMesh mesh = build(wet);
    EXPECT_EQ(Squares(mesh).count(), 128 * 128);
    EXPECT_TRUE(std::ranges::equal(mesh.getBytes(), build(dry).getBytes()));

    // 47 degrees, a hillside nobody walks: not the water's either.
    VoxelScene steep;
    steep.addLand(sBeyond, sBeyond, 0, 1.07f);
    steep.addWater(-300);
    EXPECT_TRUE(build(steep).isEmpty());

    // Where the land ends the water is open, but for the brink and a walker's radius.
    VoxelScene half;
    half.addLand({ -20, 64 }, sBeyond, 0);
    half.addWater(-300);
    const TileMesh ends = build(half);
    const Squares squares(ends);
    EXPECT_EQ(squares.at(32, 64), std::vector<std::uint8_t>{ AreaType_ground });
    EXPECT_EQ(squares.count({ 64, 72 }, sWhole), 0);
    EXPECT_EQ(squares.count({ 72, 128 }, sWhole), 56 * 128);
    EXPECT_EQ(squares.at(100, 64), std::vector<std::uint8_t>{ AreaType_water });
}

/// Under a bridge, which is an object, the water stays, and so does the bed under it.
TEST(NavTileBuildTest, aBridgeHasTheWaterUnderIt) {
    VoxelScene scene;
    scene.addLand(sBeyond, sBeyond, -400);
    scene.addWater(-300);
    scene.addFloor({ 40, 88 }, sBeyond, 0);
    const Squares squares(build(scene));
    std::vector<std::uint8_t> areas = squares.at(64, 64);
    std::ranges::sort(areas);
    EXPECT_EQ(areas, (std::vector<std::uint8_t>{ AreaType_water, AreaType_ground, AreaType_ground }));
    EXPECT_EQ(squares.at(10, 64).size(), 2u);
}

/// Land that rises out of the water by 0.6 a column: a person swims at -18, which it reaches at column 50, and the same
/// slope of an object has water with headroom under it from column 91.
TEST(NavTileBuildTest, aShoreKeepsItsOpenWaterAndItsGround) {
    VoxelScene shore;
    shore.addLand(sBeyond, sBeyond, -60, 0.6f);
    shore.addWater(0);
    VoxelScene ramp;
    ramp.addSlope(sBeyond, sBeyond, -60, 0.6f);
    ramp.addWater(0);
    const Squares land(build(shore));
    const Squares object(build(ramp));
    for (std::int32_t x = 0; x < 90; ++x) {
        EXPECT_EQ(land.at(x, 64), object.at(x, 64)) << x;
    }
    EXPECT_EQ(land.at(20, 64), std::vector<std::uint8_t>{ AreaType_water });
    EXPECT_EQ(land.at(110, 64), std::vector<std::uint8_t>{ AreaType_ground });
    EXPECT_EQ(object.at(110, 64).size(), 2u);
}

/// One field serves every size, each with water at its own depth: 18 under, it is in the land, and 4 under, over it.
TEST(NavTileBuildTest, waterIsUnderTheLandByEachWalkersOwnDepth) {
    VoxelScene scene;
    scene.addLand(sBeyond, sBeyond, -10);
    scene.addWater(0);
    const TileGeometry geometry = scene.gather(0);
    TileBuilder builder(makeGameSettings());
    const auto field = builder.fillVoxels(geometry);
    ASSERT_TRUE(field.isOk());
    EXPECT_TRUE(field.value().isUnderLand(64, 64, std::numeric_limits<std::int32_t>::lowest()));
    EXPECT_FALSE(field.value().isUnderLand(64, 64, std::numeric_limits<std::int32_t>::max()));
    for (const auto& [depth, area] : { std::pair(18, AreaType_ground), std::pair(4, AreaType_water) }) {
        const AgentVoxels size{ .mRadius = 7, .mHeight = 20, .mSwimDepth = depth };
        const auto mesh = builder.buildPolygons(field.value(), geometry.mWater, size);
        ASSERT_TRUE(mesh.isOk());
        const Squares squares(mesh.value());
        EXPECT_EQ(squares.count(), 128 * 128) << depth;
        EXPECT_EQ(squares.at(64, 64), std::vector<std::uint8_t>{ area }) << depth;
    }
}

/// Voxels are counted up from a field's bottom.
TEST(NavTileBuildTest, aFloorIsBuiltHoweverHighItLies) {
    for (const std::int32_t height : { -20000, 0, 20000 }) {
        VoxelScene scene;
        scene.addFloor(sFloor, sFloor, height);
        const TileMesh mesh = build(scene);
        EXPECT_EQ(Squares(mesh).count(), sFloorOpen) << height;
        // The floor's voxel is the one under `height`.
        EXPECT_FLOAT_EQ(mesh.view().mMinHeight, static_cast<float>(height - 1) * 0.2f);
    }

    VoxelScene water;
    water.addWater(20000);
    EXPECT_EQ(Squares(build(water)).count(), 128 * 128);
}

/// **Ground is built however far over other ground it lies**, and water over ground, up to what sixteen bits count.
TEST(NavTileBuildTest, groundFarOverOtherGroundIsBuilt) {
    for (const std::int32_t height : { 8190, 8191, 8192, 20000, 65532 }) {
        SCOPED_TRACE(height);
        VoxelScene floors;
        floors.addFloor(sFloor, sFloor, 0);
        floors.addFloor(sFloor, sFloor, height);
        const Squares squares{ build(floors) };
        EXPECT_EQ(squares.count(), sFloorOpen);
        EXPECT_EQ(squares.at(64, 64).size(), 2u);

        VoxelScene flooded;
        flooded.addFloor(sFloor, sFloor, 0);
        flooded.addWater(height);
        const Squares under{ build(flooded) };
        EXPECT_EQ(under.count(), 128 * 128);
        EXPECT_EQ(under.at(64, 64).size(), 2u);
    }
}

/// **A walker is as tall as it is**: a ceiling at its height leaves it the floor, and one a voxel lower shuts it.
TEST(NavTileBuildTest, aTallWalkerHasTheFloorsThatItFitsUnder) {
    for (const std::int32_t height : { 250, 255, 256, 300, 9000 }) {
        SCOPED_TRACE(height);
        const AgentVoxels tall{ .mRadius = sPerson.mRadius, .mHeight = height, .mSwimDepth = height };
        VoxelScene open;
        open.addFloor(sFloor, sFloor, 0);
        EXPECT_EQ(Squares(build(open, 0, tall)).count(), sFloorOpen);
        for (const std::int32_t headroom : { height - 1, height }) {
            VoxelScene roofed = open;
            roofed.addFloor(sWhole, sWhole, headroom + 1);
            EXPECT_EQ(Squares(build(roofed, 0, tall)).at(64, 64).size(), headroom < height ? 1u : 2u) << headroom;
        }
    }
}

TEST(NavTileBuildTest, nothingToWalkOnIsAnEmptyMeshAndNoFailure) {
    VoxelScene walls;
    walls.addWall(sFloor, sFloor, { 0, 30 });
    EXPECT_TRUE(build(walls).isEmpty());
    EXPECT_TRUE(build(VoxelScene()).isEmpty());
}

/// A room, a doorway and a pillar, `shift` columns to the right.
VoxelScene makeRooms(const std::int32_t shift) {
    VoxelScene scene;
    scene.addFloor({ 10 + shift, 118 + shift }, sFloor, 0);
    scene.addWall({ 58 + shift, 70 + shift }, { 10, 50 }, { 0, 40 });
    scene.addWall({ 58 + shift, 70 + shift }, { 74, 118 }, { 0, 40 });
    scene.addFloor({ 80 + shift, 118 + shift }, { 90, 118 }, 4);
    return scene;
}

/// A contour is drawn to within 1.3 voxels, so its edge lies no further than two squares from the voxels'.
constexpr std::int32_t sContourReach = 2;

TEST(NavTileBuildTest, aSceneAcrossTwoTilesIsOpenWhereItIsInsideOne) {
    const Squares inside(build(makeRooms(0)));
    EXPECT_GT(inside.count(), 4000);
    // The border goes through the first room, the doorway and the second room.
    for (const std::int32_t shift : { 90, 64, 30 }) {
        const VoxelScene scene = makeRooms(shift);
        const Squares left(build(scene, 0));
        const Squares right(build(scene, 1));
        const auto isOpen = [&](const std::int32_t x, const std::int32_t y) {
            const std::int32_t at = x + shift;
            return !(at < 128 ? left.at(at, y) : right.at(at - 128, y)).empty();
        };
        for (std::int32_t y = sContourReach; y < 128 - sContourReach; ++y) {
            for (std::int32_t x = sContourReach; x < 128 - sContourReach; ++x) {
                const std::int32_t open = inside.count(
                    { x - sContourReach, x + sContourReach + 1 }, { y - sContourReach, y + sContourReach + 1 }
                );
                if (open == 0 || open == 25) {
                    ASSERT_EQ(isOpen(x, y), open == 25) << shift << " " << x << " " << y;
                }
            }
        }
        EXPECT_NEAR(left.count() + right.count(), inside.count(), 11) << shift << "a corner drawn another way";
    }
}

TEST(NavTileBuildTest, theWidestWalkerHasTilesThatJoin) {
    const BuildSettings settings = makeGameSettings();
    VoxelScene scene;
    scene.addFloor({ 20, 236 }, { 20, 108 }, 0);
    // In radii of 13 voxels at most, which with the brink's one takes 14 off either side of the 88 rows.
    for (const float radius : { 13.0f, 14.0f, 40.0f }) {
        const AgentBounds bounds{ .mShapeType = CollisionShapeType::Cylinder,
            .mHalfExtents = osg::Vec3f(radius - 0.5f, radius - 0.5f, 10.0f) * sVoxel };
        const auto size = toVoxels(bounds, settings);
        ASSERT_TRUE(size.has_value());
        EXPECT_EQ(size->mRadius, 13);
        const Squares left(build(scene, 0, *size));
        const Squares right(build(scene, 1, *size));
        EXPECT_EQ(left.count(), (128 - 34) * 60);
        EXPECT_EQ(right.count(), (222 - 128) * 60);
        EXPECT_EQ(left.count({ 127, 128 }, sWhole), 60);
        EXPECT_EQ(right.count({ 0, 1 }, sWhole), 60);
    }
}

TEST(NavTileBuildTest, whatCannotBeCountedInVoxelsIsAnError) {
    const BuildSettings settings = makeGameSettings();
    TileBuilder builder(settings);
    const auto fill = [&](const float height) {
        std::vector<GroundTriangle> triangles{ { .mArea = AreaType_ground,
            .mVertices = { glm::vec3(0, 0, height), glm::vec3(0, 9, 0), glm::vec3() } } };
        TileGeometry geometry;
        GroundBuilder{}.setGround(geometry, {}, triangles);
        return builder.fillVoxels(geometry);
    };
    EXPECT_TRUE(fill(1000.0f).isOk());
    for (const float height : { 1e9f, -1e9f, std::numeric_limits<float>::infinity() }) {
        const auto field = fill(height);
        ASSERT_FALSE(field.isOk());
        EXPECT_EQ(field.error(), BuildError::OutOfRange);
    }

    // Ground that reaches a voxel further than is counted, with one left over its highest, and water that does. A
    // voxel is a quarter of a unit tall, so that each height is exact.
    BuildSettings whole = settings;
    whole.mRecastScaleFactor = 1.0f;
    whole.mCellHeight = 0.25f;
    TileBuilder tall(whole);
    for (const std::int32_t past : { 0, 1 }) {
        const std::int32_t highest = SolidField::sHeightMost - 1 + past;
        TileGeometry ground;
        ground.mVertices = { { 0, 0, 0 }, { 9, 0, 0 }, { 0, 9, 0 } };
        ground.mIndices = { 0, 1, 2 };
        ground.mAreas = { AreaType_ground };
        const auto low = tall.fillVoxels(ground);
        ASSERT_TRUE(low.isOk());
        const std::array high{ WaterPlane{ .mMin = glm::vec2(-1e6f),
            .mMax = glm::vec2(1e6f),
            .mLevel = static_cast<float>(highest + sPerson.mSwimDepth) * whole.mCellHeight } };
        EXPECT_EQ(tall.buildPolygons(low.value(), high, sPerson).isOk(), past == 0);
        ground.mVertices[2].z = static_cast<float>(highest) * whole.mCellHeight;
        EXPECT_EQ(tall.fillVoxels(ground).isOk(), past == 0);
    }

    VoxelScene scene;
    const TileGeometry geometry = scene.gather(0);
    const auto field = builder.fillVoxels(geometry);
    ASSERT_TRUE(field.isOk());
    const std::vector<WaterPlane> water{ { .mMin = {}, .mMax = {}, .mLevel = 1e9f } };
    const auto mesh = builder.buildPolygons(field.value(), water, sPerson);
    ASSERT_FALSE(mesh.isOk());
    EXPECT_EQ(mesh.error(), BuildError::OutOfRange);

    // Each endpoint fits a world voxel, but the two are 2^31 voxels apart.
    BuildSettings fine = settings;
    fine.mRecastScaleFactor = 1.0f;
    fine.mCellHeight = 0x1p-10f;
    TileBuilder small(fine);
    TileGeometry far;
    far.mVertices = { { 0, 0, -0x1p20f }, { 0, 1, 0x1p20f }, { 1, 0, 0 } };
    EXPECT_FALSE(small.fillVoxels(far).isOk());
    for (const float level : { 0x1p21f + 1, -0x1p21f - 1 }) {
        far.mVertices = { { 0, 0, level } };
        EXPECT_FALSE(small.fillVoxels(far).isOk());
    }

    const auto dry = small.fillVoxels({});
    ASSERT_TRUE(dry.isOk());
    const auto flood = [](const float level) {
        return WaterPlane{ .mMin = glm::vec2(-1e6f), .mMax = glm::vec2(1e6f), .mLevel = level };
    };
    for (const float level : { 0x1p21f + 1, -0x1p21f }) {
        EXPECT_FALSE(small.buildPolygons(dry.value(), std::array{ flood(level) }, sPerson).isOk());
    }
    const std::array sheets{ flood(-0x1p20f), flood(0x1p20f) };
    EXPECT_FALSE(small.buildPolygons(dry.value(), sheets, sPerson).isOk());
}

/// **What is parked far under a room takes no ground from it**: both are in the tile, each at its height, and found.
TEST(NavTileBuildTest, aFloorFarOverAnotherIsBuiltAndFound) {
    constexpr std::int32_t apart = 120000;
    VoxelScene scene;
    scene.addFloor(sFloor, sFloor, -apart);
    scene.addFloor(sFloor, sFloor, 0);
    const TileMesh mesh = build(scene);
    const auto isOver = [](const VoxelCorner& corner) { return corner.mHeight > apart; };
    const auto corners = mesh.view().mVertices;
    ASSERT_EQ(corners.size(), 16u);
    EXPECT_EQ(std::ranges::count_if(corners, isOver), 8);
    for (const VoxelCorner& corner : corners) {
        EXPECT_EQ(corner.mHeight, isOver(corner) ? apart + 1 : 1);
    }

    const BuildSettings settings = makeGameSettings();
    const auto tile = makeGraphTile(TileBlock(mesh), {}, sPerson, TilePosition(0, 0), settings);
    ASSERT_TRUE(tile.isOk());
    const float middle = 64 * settings.mCellSize;
    for (const float height : { 0.0f, static_cast<float>(-apart) * settings.mCellHeight }) {
        SCOPED_TRACE(height);
        const auto found = tile.value().findNearest(
            glm::vec3(middle, height, middle), glm::vec3(1.0f), Flag_walk, std::numeric_limits<float>::max()
        );
        ASSERT_TRUE(found.has_value());
        EXPECT_NEAR(found->mPlace.y, height, settings.mCellHeight);
    }
    const glm::vec3 between(middle, static_cast<float>(-apart) * settings.mCellHeight * 0.5f, middle);
    EXPECT_FALSE(
        tile.value().findNearest(between, glm::vec3(1.0f), Flag_walk, std::numeric_limits<float>::max()).has_value()
    );
}

/// Floors 30 voxels apart, each cut into pieces of `across` columns by one row that no other of the same area touches,
/// a row's laid a column off the next one's, and one floor more of a single area, so that something lies far from an
/// edge. The last floor ends at `columns`.
VoxelScene makePieces(const std::int32_t floors, const std::int32_t across, const std::int32_t columns) {
    constexpr std::array<AreaType, 4> areas{ AreaType_ground, AreaType_water, AreaType_door, AreaType_pathgrid };
    VoxelScene scene;
    scene.addFloor({ 40, 80 }, { 40, 80 }, -30);
    for (std::int32_t floor = 0; floor < floors; ++floor) {
        const std::int32_t end = floor + 1 == floors ? columns : 128;
        for (std::int32_t row = 0; row < 128; ++row) {
            for (std::int32_t piece = 0; piece * across < end; ++piece) {
                const std::int32_t first = piece * across - row % 2;
                scene.addFloor(
                    { first, first + across }, { row, row + 1 }, 30 * floor,
                    areas[static_cast<std::size_t>(piece % 2 + 2 * (row % 2))]
                );
            }
        }
    }
    return scene;
}

/// **A tile past what its numbers can name is an error that says which**, and one short of it is built.
TEST(NavTileBuildTest, aTileOfMoreThanItsNumbersNameIsAnError) {
    BuildSettings settings = makeGameSettings();
    settings.mRegionMinArea = 0;
    // One that wears nothing off.
    const AgentVoxels thin{ .mRadius = 0, .mHeight = 20, .mSwimDepth = 18 };
    const auto getError = [&](const VoxelScene& scene) -> std::optional<BuildError> {
        const TileGeometry geometry = scene.gather(0);
        TileBuilder builder(settings);
        const auto field = builder.fillVoxels(geometry);
        const auto mesh = builder.buildPolygons(field.value(), {}, thin);
        return mesh.isOk() ? std::nullopt : std::optional(mesh.error());
    };
    // 16,384 pieces of a column a floor, and 32,767 regions have a number.
    EXPECT_EQ(getError(makePieces(3, 1, 128)), BuildError::TooManyRegions);
    // 8192 pieces of two columns a floor, each of six corners, and 65,533 corners have a number.
    EXPECT_EQ(getError(makePieces(3, 2, 128)), BuildError::TooManyCorners);
    EXPECT_EQ(getError(makePieces(1, 2, 128)), std::nullopt);
    // Four triangles a piece, and 32,767 polygons have a number.
    settings.mMaxVertsPerPoly = 3;
    EXPECT_EQ(getError(makePieces(2, 2, 16)), BuildError::TooManyPolygons);
    EXPECT_EQ(getError(makePieces(1, 2, 112)), std::nullopt);
}

TEST(NavTileGeometryTest, theOrderThingsCameInDoesNotMatter) {
    VoxelScene scene = makeRooms(0);
    scene.addLand(sBeyond, sBeyond, -9, 0.2f);
    scene.addWater(-4);
    scene.addWater(3);
    const TileGeometry one = scene.gather(0);
    const TileGeometry other = scene.gather(0, true);
    EXPECT_EQ(one.mVertices, other.mVertices);
    EXPECT_EQ(one.mIndices, other.mIndices);
    EXPECT_EQ(one.mAreas, other.mAreas);
    EXPECT_EQ(one.mLandTriangles, 2u);
    EXPECT_EQ(other.mLandTriangles, 2u);
    ASSERT_EQ(one.mWater.size(), 2u);
    ASSERT_EQ(other.mWater.size(), 2u);
    for (std::size_t i = 0; i < 2; ++i) {
        EXPECT_EQ(one.mWater[i].mLevel, other.mWater[i].mLevel);
    }
}

TEST(NavTileGeometryTest, aSharedCornerIsKeptOnceAndATriangleOfNoNumberLeftOut) {
    const glm::vec3 a(0, 0, 0);
    const glm::vec3 b(1, 0, 0);
    const glm::vec3 c(0, 1, 0);
    const glm::vec3 d(1, 1, 5);
    const glm::vec3 none(std::numeric_limits<float>::quiet_NaN(), 0, 0);
    // The land comes first, though its area sorts behind the object's.
    std::vector<GroundTriangle> land{ { .mArea = AreaType_ground, .mVertices = { b, d, c } },
        { .mArea = AreaType_ground, .mVertices = { a, none, c } } };
    std::vector<GroundTriangle> objects{ { .mArea = AreaType_null, .mVertices = { glm::vec3(-0.0f, 0, 0), b, c } },
        { .mArea = AreaType_null, .mVertices = { b, none, c } } };
    TileGeometry geometry;
    GroundBuilder builder;
    builder.setGround(geometry, land, objects);
    ASSERT_EQ(geometry.mVertices, (std::vector<glm::vec3>{ { 0, 0, 0 }, { 0, 1, 0 }, { 1, 0, 0 }, { 1, 1, 5 } }));
    EXPECT_FALSE(std::signbit(geometry.mVertices[0].x));
    EXPECT_EQ(geometry.mIndices, (std::vector<std::int32_t>{ 2, 3, 1, 0, 2, 1 }));
    EXPECT_EQ(geometry.mAreas, (std::vector<AreaType>{ AreaType_ground, AreaType_null }));
    EXPECT_EQ(geometry.mLandTriangles, 1u);

    builder.setGround(geometry, {}, {});
    EXPECT_TRUE(geometry.mVertices.empty());
    EXPECT_TRUE(geometry.mIndices.empty());
    EXPECT_TRUE(geometry.mAreas.empty());
    EXPECT_EQ(geometry.mLandTriangles, 0u);

    const glm::vec3 below(0, 0, -1);
    const glm::vec3 left(-1, 0, 0);
    objects = { { .mArea = AreaType_ground, .mVertices = { left, a, below } },
        { .mArea = AreaType_door, .mVertices = { below, left, a } },
        { .mArea = AreaType_ground, .mVertices = { left, below, a } } };
    builder.setGround(geometry, {}, objects);
    EXPECT_EQ(geometry.mVertices, (std::vector<glm::vec3>{ left, below, a }));
    EXPECT_EQ(geometry.mIndices, (std::vector<std::int32_t>{ 1, 0, 2, 0, 1, 2, 0, 2, 1 }));
    EXPECT_EQ(geometry.mAreas, (std::vector<AreaType>{ AreaType_door, AreaType_ground, AreaType_ground }));
}

TEST(NavAgentVoxelsTest, aSizeIsTakenUpToWholeVoxelsAndItsSwimDepthDown) {
    const BuildSettings settings = makeGameSettings();
    // A person of the game: across the box's diagonal 29.28 * 1.41421 / 6.8 = 6.09, up 2 * 66.5 / 6.8 = 19.56, and
    // under the water 1.9 * 66.5 / 6.8 = 18.58.
    const AgentBounds person{ .mShapeType = CollisionShapeType::Aabb, .mHalfExtents = { 29.28f, 28.48f, 66.5f } };
    EXPECT_EQ(toVoxels(person, settings), sPerson);

    // The box turned with its walker: 29.28 / 6.8 = 4.31.
    AgentBounds turned = person;
    turned.mShapeType = CollisionShapeType::RotatingBox;
    EXPECT_EQ(toVoxels(turned, settings), (AgentVoxels{ .mRadius = 5, .mHeight = 20, .mSwimDepth = 18 }));

    // 2 * 6 / 6.8 = 1.76 is 2 high, one under what Recast takes, and 2 * 7 / 6.8 = 2.06 is 3.
    EXPECT_EQ(
        toVoxels({ .mShapeType = CollisionShapeType::Cylinder, .mHalfExtents = { 9, 9, 6 } }, settings), std::nullopt
    );
    EXPECT_TRUE(
        toVoxels({ .mShapeType = CollisionShapeType::Cylinder, .mHalfExtents = { 9, 9, 7 } }, settings).has_value()
    );
    EXPECT_EQ(
        toVoxels({ .mShapeType = CollisionShapeType::Cylinder, .mHalfExtents = { 0, 0, 7 } }, settings), std::nullopt
    );
}

/// A radius and 3 columns, no more than the setting: what lies past them moves nothing.
TEST(NavAgentVoxelsTest, aWalkersBorderIsItsOwn) {
    BuildSettings settings = makeGameSettings();
    for (const auto& [radius, border] : { std::pair(1, 4), std::pair(7, 10), std::pair(13, 16), std::pair(14, 16) }) {
        EXPECT_EQ(getBorder({ .mRadius = radius, .mHeight = 20, .mSwimDepth = 18 }, settings), border) << radius;
    }
    VoxelScene scene;
    scene.addFloor({ -16, 144 }, { -16, 144 }, 0);
    scene.addWall({ 60, 70 }, { -16, 90 }, { 0, 40 });
    VoxelScene walled = scene;
    // From 10 columns past the tile's edges on.
    walled.addWall({ -16, -10 }, { -16, 144 }, { 0, 40 });
    walled.addWall({ 138, 144 }, { -16, 144 }, { 0, 40 });
    EXPECT_TRUE(std::ranges::equal(build(scene).getBytes(), build(walled).getBytes()));

    settings.mBorderSize = 10;
    EXPECT_TRUE(std::ranges::equal(build(scene).getBytes(), build(scene.gather(0), sPerson, settings).getBytes()));
}

/// Floors at a few heights and walls between them, drawn from `seed`.
VoxelScene makeRandomScene(const std::uint32_t seed) {
    std::mt19937 random(seed);
    const auto draw = [&](const std::int32_t least, const std::int32_t most) {
        return least + static_cast<std::int32_t>(random() % static_cast<std::uint32_t>(most - least + 1));
    };
    const auto rows = [&](const std::int32_t least, const std::int32_t most) {
        const std::int32_t begin = draw(-16, 120);
        return Rows{ begin, begin + draw(least, most) };
    };
    VoxelScene scene;
    for (std::int32_t i = 0; i < 6; ++i) {
        scene.addFloor(rows(20, 90), rows(20, 90), draw(-3, 3) * 4);
    }
    for (std::int32_t i = 0; i < 12; ++i) {
        const std::int32_t bottom = draw(-12, 20);
        scene.addWall(rows(1, 30), rows(1, 30), { bottom, bottom + draw(1, 30) });
    }
    if (seed % 2 == 0) {
        scene.addWater(draw(0, 40));
    }
    return scene;
}

constexpr std::uint32_t sSeeds = 24;

TEST(NavTileBuildTest, twoBuildsAreEqualToTheByte) {
    const BuildSettings settings = makeGameSettings();
    TileBuilder builder(settings);
    std::size_t polygons = 0;
    for (std::uint32_t seed = 0; seed < sSeeds; ++seed) {
        const VoxelScene scene = makeRandomScene(seed);
        const TileGeometry geometry = scene.gather(0);
        const auto field = builder.fillVoxels(geometry);
        ASSERT_TRUE(field.isOk());
        const auto mesh = builder.buildPolygons(field.value(), geometry.mWater, sPerson);
        ASSERT_TRUE(mesh.isOk());
        EXPECT_EQ(mesh.value(), build(scene.gather(0, true), sPerson, settings)) << seed;
        polygons += mesh.value().getPolygonCount();
    }
    EXPECT_GT(polygons, 10 * sSeeds) << "the scenes hold something";
}

/// **No polygon comes nearer a pillar than the walker's radius, but for the one square its simplified edge may take.**
/// Counted as Recast wears the floor away: 2 for a step along a side and 3 for one across a corner, up to twice the
/// radius.
TEST(NavTileBuildTest, noPolygonComesNearerAPillarThanTheWalkersRadiusButByOneSquare) {
    std::mt19937 random(7);
    const auto draw = [&](const std::uint32_t below) { return static_cast<std::int32_t>(random() % below); };
    for (const std::int32_t radius : { 4, 7, 13 }) {
        std::int32_t looked = 0;
        std::int32_t nearest = std::numeric_limits<std::int32_t>::max();
        for (std::int32_t scene = 0; scene < 8; ++scene) {
            VoxelScene pillars;
            pillars.addFloor({ -16, 144 }, { -16, 144 }, 0);
            std::vector<std::pair<Rows, Rows>> stand;
            for (std::int32_t i = 0; i < 8; ++i) {
                const std::int32_t x = draw(120);
                const std::int32_t y = draw(120);
                stand.emplace_back(Rows{ x, x + 1 + draw(12) }, Rows{ y, y + 1 + draw(12) });
                pillars.addWall(stand.back().first, stand.back().second, { 0, 60 });
            }
            const Squares open(build(pillars, 0, { .mRadius = radius, .mHeight = 20, .mSwimDepth = 18 }));
            for (std::int32_t y = 0; y < 128; ++y) {
                for (std::int32_t x = 0; x < 128; ++x) {
                    if (open.at(x, y).empty()) {
                        continue;
                    }
                    ++looked;
                    for (const auto& [columns, rows] : stand) {
                        const std::int32_t along = std::max({ columns.mBegin - x, x - columns.mEnd + 1, 0 });
                        const std::int32_t up = std::max({ rows.mBegin - y, y - rows.mEnd + 1, 0 });
                        nearest = std::min(nearest, 2 * std::max(along, up) + std::min(along, up));
                    }
                }
            }
        }
        EXPECT_GT(looked, 1000) << radius;
        EXPECT_GE(nearest, 2 * radius - 3) << radius;
        EXPECT_LE(nearest, 2 * radius) << radius << ": the floor beside a pillar is open";
    }
}

/// **A link that ends at the foot of a wall is joined, whatever the wall's angle and the walker's width**, where the
/// radius alone would miss it: the outline may lie the contour's error further off.
TEST(NavTileBuildTest, theFootOfAWallIsInReachOfTheGround) {
    const BuildSettings settings = makeGameSettings();
    TileBuilder builder(settings);
    for (const std::int32_t radius : { 1, 4, 7, 13 }) {
        const AgentVoxels size{ .mRadius = radius, .mHeight = 20, .mSwimDepth = 18 };
        std::size_t pastRadius = 0;
        for (std::int32_t i = 0; i < 12; ++i) {
            SCOPED_TRACE(testing::Message() << "radius " << radius << " turn " << i);
            // Ground on one side of a line through the middle of the tile, which a wall stands on.
            const float angle = 0.13f + 0.5f * static_cast<float>(i);
            const glm::vec3 along(std::cos(angle), std::sin(angle), 0);
            const glm::vec3 out(-along.y, along.x, 0);
            const glm::vec3 middle(64.3f, 63.8f, 0.1f);
            const glm::vec3 from = middle - along * 200.0f;
            const glm::vec3 to = middle + along * 200.0f;
            const glm::vec3 up(0, 0, 80);
            std::vector<GroundTriangle> ground;
            const auto add = [&](const glm::vec3& a, const glm::vec3& b, const glm::vec3& c) {
                ground.push_back({ .mArea = AreaType_ground, .mVertices = { a * sVoxel, b * sVoxel, c * sVoxel } });
            };
            add(from, to + out * 200.0f, to);
            add(from, from + out * 200.0f, to + out * 200.0f);
            add(from, to + up, to);
            add(from, from + up, to + up);
            TileGeometry geometry;
            GroundBuilder{}.setGround(geometry, {}, ground);

            const auto field = builder.fillVoxels(geometry);
            ASSERT_TRUE(field.isOk());
            const auto mesh = builder.buildPolygons(field.value(), {}, size);
            ASSERT_TRUE(mesh.isOk());
            const auto tile = makeGraphTile(TileBlock(mesh.value()), {}, size, TilePosition(0, 0), settings);
            ASSERT_TRUE(tile.isOk());
            for (std::int32_t step = -20; step <= 20; ++step) {
                const glm::vec3 foot = (middle + along * static_cast<float>(step) + out * 0.01f) * sVoxel;
                const glm::vec3 end = toNavMeshCoordinates(settings, Convert::toOsg(foot));
                const auto landing
                    = tile.value().findNearest(end, glm::vec3(4, 1, 4), Flag_walk, std::numeric_limits<float>::max());
                ASSERT_TRUE(landing.has_value());
                const float distance = glm::length(glm::vec2(landing->mPlace.x - end.x, landing->mPlace.z - end.z));
                EXPECT_LE(distance, tile.value().getLinkReach());
                pastRadius += distance > static_cast<float>(radius) * settings.mCellSize ? 1 : 0;
            }
        }
        EXPECT_GT(pastRadius, 12 * 41 / 2) << radius;
    }
}

/// Adds a quad told in voxels, the first two of its corners at `low` and the others at `high`.
void add(
    std::vector<GroundTriangle>& ground,
    const std::array<glm::vec2, 4>& corners,
    const float low,
    const float high
) {
    const auto place
        = [&](const std::size_t corner) { return glm::vec3(corners[corner], corner < 2 ? low : high) * sVoxel; };
    ground.push_back({ AreaType_ground, { place(0), place(1), place(2) } });
    ground.push_back({ AreaType_ground, { place(0), place(2), place(3) } });
}

/// **A pathgrid's end joins the nearest ground that no wall stands before**, in whichever of four rooms it lies whose
/// thin walls meet, square or at 65 degrees, and on a floor that ends beside a wall. A door's end reaches no square
/// corner.
TEST(NavTileBuildTest, anEndInACornerJoinsItsOwnRoom) {
    const BuildSettings settings = makeGameSettings();
    TileBuilder builder(settings);
    const glm::vec2 middle(64.3f, 63.8f);
    const auto across = [](const glm::vec2& a, const glm::vec2& b) { return a.x * b.y - a.y * b.x; };
    for (const std::int32_t radius : { 4, 7, 10 }) {
        const AgentVoxels size{ .mRadius = radius, .mHeight = 20, .mSwimDepth = 18 };
        std::size_t doors = 0;
        for (std::int32_t turn = 0; turn < 12; ++turn) {
            for (const auto& [corner, isLedge] :
                { std::pair(90.0f, false), std::pair(65.0f, false), std::pair(90.0f, true), std::pair(65.0f, true) }) {
                SCOPED_TRACE(
                    testing::Message() << "radius " << radius << " turn " << turn << " corner " << corner << " ledge "
                                       << isLedge
                );
                const float angle = 0.13f + 0.5f * static_cast<float>(turn);
                const glm::vec2 along(std::cos(angle), std::sin(angle));
                const float second = angle + glm::radians(corner);
                const glm::vec2 aside(std::cos(second), std::sin(second));
                std::vector<GroundTriangle> ground;
                const auto addQuad = [&](const glm::vec2& a, const glm::vec2& b, const glm::vec2& c, const glm::vec2& d,
                                         const float low, const float high) {
                    const auto place = [&](const glm::vec2& at) { return middle + at * 200.0f; };
                    add(ground, { place(a), place(b), place(c), place(d) }, low, high);
                };
                // With a ledge, the floor ends where the second wall would stand.
                const glm::vec2 back = isLedge ? glm::vec2(0, 0) : -along;
                addQuad(back - aside, back + aside, along + aside, along - aside, 0.1f, 0.1f);
                addQuad(-along, along, along, -along, 0.1f, 80);
                if (!isLedge) {
                    addQuad(-aside, aside, aside, -aside, 0.1f, 80);
                }
                TileGeometry geometry;
                GroundBuilder{}.setGround(geometry, {}, ground);
                std::vector<glm::vec2> rooms{ along + aside, along - aside };
                if (!isLedge) {
                    rooms.insert(rooms.end(), { aside - along, -along - aside });
                }
                for (const glm::vec2& room : rooms) {
                    const auto place = [&](const float way) {
                        return Convert::toOsg(glm::vec3(middle + room * way, 0.1f) * sVoxel);
                    };
                    for (const AreaType area : { AreaType_pathgrid, AreaType_door }) {
                        geometry.mLinks.push_back({ .mStart = place(0.05f), .mEnd = place(30), .mArea = area });
                    }
                }

                const auto field = builder.fillVoxels(geometry);
                ASSERT_TRUE(field.isOk());
                const auto mesh = builder.buildPolygons(field.value(), {}, size);
                ASSERT_TRUE(mesh.isOk());
                const auto tile = makeGraphTile(TileBlock(mesh.value()), geometry, size, TilePosition(0, 0), settings);
                ASSERT_TRUE(tile.isOk());
                for (std::size_t i = 0; i < rooms.size(); ++i) {
                    const glm::vec3 end = toNavMeshCoordinates(settings, geometry.mLinks[2 * i].mStart);
                    const glm::vec3 other = toNavMeshCoordinates(settings, geometry.mLinks[2 * i].mEnd);
                    const GraphLanding* const landing = tile.value().findLanding(end, other, AreaType_pathgrid);
                    ASSERT_NE(landing, nullptr) << i;
                    const glm::vec2 at = glm::vec2(landing->mPlace.x, landing->mPlace.z) / settings.mCellSize - middle;
                    EXPECT_GT(across(along, at) * across(along, rooms[i]), 0) << i << ": past the first wall";
                    EXPECT_GT(across(aside, at) * across(aside, rooms[i]), 0) << i << ": past the second";
                    doors += corner == 90 && tile.value().findLanding(end, other, AreaType_door) != nullptr ? 1 : 0;
                }
            }
        }
        EXPECT_LT(doors, 8u) << radius;
    }
}

/// A link runs along a wall from a corner of 65 degrees, whose ground is further off than a walker's touch. A post
/// that the link passes by stands before that ground, and then the end alone sees it.
TEST(NavTileBuildTest, groundFurtherThanATouchSeesTheWholeLink) {
    const BuildSettings settings = makeGameSettings();
    TileBuilder builder(settings);
    const AgentVoxels size{ .mRadius = 4, .mHeight = 20, .mSwimDepth = 18 };
    const glm::vec2 corner(40.3f, 30.2f);
    const float turn = glm::radians(65.0f);
    for (const bool hasPost : { false, true }) {
        SCOPED_TRACE(hasPost);
        std::vector<GroundTriangle> ground;
        add(ground, { glm::vec2(-50, -50), glm::vec2(-50, 200), glm::vec2(200, 200), glm::vec2(200, -50) }, 0.1f, 0.1f);
        const auto addWall = [&](const glm::vec2& from, const glm::vec2& to) {
            add(ground, { corner + from, corner + to, corner + to, corner + from }, 0.1f, 80);
        };
        addWall({ 0, 0 }, { 150, 0 });
        addWall({ 0, 0 }, glm::vec2(std::cos(turn), std::sin(turn)) * 150.0f);
        if (hasPost) {
            addWall({ 22, 1.5f }, { 22, 9 });
        }
        TileGeometry geometry;
        GroundBuilder{}.setGround(geometry, {}, ground);
        const auto place = [&](const float x, const float y) {
            return Convert::toOsg(glm::vec3(corner + glm::vec2(x, y), 0.1f) * sVoxel);
        };
        geometry.mLinks = { { .mStart = place(0.8f, 0.5f), .mEnd = place(45, 0.8f), .mArea = AreaType_pathgrid } };

        const auto field = builder.fillVoxels(geometry);
        ASSERT_TRUE(field.isOk());
        const auto mesh = builder.buildPolygons(field.value(), {}, size);
        ASSERT_TRUE(mesh.isOk());
        const auto tile = makeGraphTile(TileBlock(mesh.value()), geometry, size, TilePosition(0, 0), settings);
        ASSERT_TRUE(tile.isOk());
        const glm::vec3 start = toNavMeshCoordinates(settings, geometry.mLinks[0].mStart);
        const glm::vec3 end = toNavMeshCoordinates(settings, geometry.mLinks[0].mEnd);
        const GraphLanding* const landing = tile.value().findLanding(start, end, AreaType_pathgrid);
        ASSERT_NE(landing, nullptr);
        EXPECT_EQ(landing->mSight, hasPost ? LandingSight::EndOnly : LandingSight::Whole);
        const glm::vec2 way = glm::vec2(landing->mPlace.x, landing->mPlace.z) - glm::vec2(start.x, start.z);
        EXPECT_GT(glm::length(way), tile.value().getLinkReach());
        EXPECT_NE(tile.value().findLanding(end, start, AreaType_pathgrid), nullptr) << "a touch from the wall";
    }
}

TEST(NavTileBuildTest, aWiderWalkersFloorLiesInANarrowersToTheContoursError) {
    std::int32_t looked = 0;
    for (std::uint32_t seed = 0; seed < sSeeds; ++seed) {
        const VoxelScene scene = makeRandomScene(seed);
        const Squares narrow(build(scene, 0, { .mRadius = 4, .mHeight = 20, .mSwimDepth = 18 }));
        const Squares wide(build(scene, 0, { .mRadius = 9, .mHeight = 20, .mSwimDepth = 18 }));
        for (std::int32_t y = 0; y < 128; ++y) {
            for (std::int32_t x = 0; x < 128; ++x) {
                if (wide.at(x, y).empty()) {
                    continue;
                }
                ++looked;
                const Rows columns{ std::max(0, x - sContourReach), std::min(128, x + sContourReach + 1) };
                const Rows rows{ std::max(0, y - sContourReach), std::min(128, y + sContourReach + 1) };
                ASSERT_GT(narrow.count(columns, rows), 0) << seed << " " << x << " " << y;
            }
        }
    }
    EXPECT_GT(looked, 10000);
}
} // namespace
} // namespace Nav::Tests
