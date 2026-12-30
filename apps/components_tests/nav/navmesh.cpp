#include <algorithm>
#include <cstdint>
#include <functional>
#include <utility>
#include <vector>

#include <gtest/gtest.h>

#include <components/nav/mesh/navmesh.hpp>
#include <components/nav/tile/tilearea.hpp>
#include <components/nav/tile/tilebytes.hpp>
#include <components/nav/tile/tilemesh.hpp>

#include "settings.hpp"
#include "voxelscene.hpp"

namespace Nav {
namespace {
const TileRange sEverywhere{ .mBegin = { -100, -100 }, .mEnd = { 100, 100 } };

struct NavMeshTest : testing::Test {
    Settings mSettings = [] {
        Settings settings = Tests::makeSettings();
        settings.mRecast = Tests::makeGameSettings();
        settings.mMaxTilesNumber = 5;
        return settings;
    }();
    NavMesh mMesh{ mSettings.mRecast, mSettings.mDetour, mSettings.mMaxTilesNumber };
    TileMesh mFloor = [] {
        Tests::VoxelScene scene;
        scene.addFloor({ -16, 144 }, { -16, 144 }, 0);
        return Tests::build(scene);
    }();

    void moveTo(const TilePosition& centre) {
        mMesh.setArea({ .mCentre = centre, .mReach = TileReach::holdingAtMost(5), .mLoaded = sEverywhere });
    }

    void put(const TilePosition& tile) {
        auto bytes = makeTileBytes(mFloor, {}, Tests::sPerson, tile, mSettings.mRecast);
        ASSERT_TRUE(bytes.isOk());
        mMesh.put(tile, std::move(bytes.value()));
    }

    std::vector<TilePosition> getTiles() const {
        std::vector<TilePuts> puts;
        mMesh.collectTiles(puts);
        std::vector<TilePosition> tiles(puts.size());
        std::ranges::transform(puts, tiles.begin(), &TilePuts::mTile);
        std::ranges::sort(tiles, std::less());
        return tiles;
    }

    bool isInDetour(const TilePosition& tile) const {
        const auto queries = mMesh.query();
        return queries->mWhole.getAttachedNavMesh()->getTileAt(tile.x(), tile.y(), 0) != nullptr;
    }
};

TEST_F(NavMeshTest, aTileIsHadOnceItIsPutAndOneWithNothingToWalkOnAsWell) {
    moveTo({ 0, 0 });
    EXPECT_EQ(mMesh.getState({ 0, 0 }), TileState::Unknown);
    EXPECT_EQ(mMesh.getState({ 1, 0 }), TileState::Unknown);

    put({ 0, 0 });
    mMesh.putEmpty({ 1, 0 });
    EXPECT_EQ(mMesh.getState({ 0, 0 }), TileState::Walkable);
    EXPECT_EQ(mMesh.getState({ 1, 0 }), TileState::Empty);
    EXPECT_EQ(getTiles(), (std::vector<TilePosition>{ { 0, 0 } }));
    EXPECT_TRUE(isInDetour({ 0, 0 }));
    EXPECT_FALSE(isInDetour({ 1, 0 }));

    mMesh.putEmpty({ 0, 0 });
    EXPECT_EQ(mMesh.getState({ 0, 0 }), TileState::Empty);
    EXPECT_FALSE(isInDetour({ 0, 0 })) << "the ground went";
}

TEST_F(NavMeshTest, aTilePutAgainIsAnotherAndIsCounted) {
    moveTo({ 0, 0 });
    put({ 0, 0 });
    put({ 0, 1 });
    std::vector<TilePuts> before;
    mMesh.collectTiles(before);
    const std::uint64_t revision = mMesh.getRevision();
    put({ 0, 0 });
    std::vector<TilePuts> after;
    mMesh.collectTiles(after);

    EXPECT_GT(mMesh.getRevision(), revision);
    ASSERT_EQ(after.size(), 2u);
    ASSERT_EQ(before.size(), 2u);
    for (std::size_t i = 0; i < 2; ++i) {
        const bool isPutAgain = after[i].mTile == TilePosition(0, 0);
        EXPECT_EQ(after[i].mPuts, isPutAgain ? 2u : 1u);
        EXPECT_EQ(after[i].mRevision != before[i].mRevision, isPutAgain);
    }
}

/// **A tile that left the area is gone from this call**, and Detour's mesh lets go of one a call after it.
TEST_F(NavMeshTest, aTileThatLeftIsNotHadAndGoesOneAtATime) {
    moveTo({ 0, 0 });
    put({ 0, 0 });
    put({ -1, 0 });
    put({ 0, 1 });
    moveTo({ 1, 0 });
    EXPECT_EQ(getTiles(), (std::vector<TilePosition>{ { 0, 0 } }));
    EXPECT_EQ(mMesh.getState({ -1, 0 }), TileState::Unknown);

    EXPECT_TRUE(mMesh.removeLeft());
    EXPECT_NE(isInDetour({ -1, 0 }), isInDetour({ 0, 1 }));
    EXPECT_TRUE(mMesh.removeLeft());
    EXPECT_FALSE(isInDetour({ -1, 0 }));
    EXPECT_FALSE(isInDetour({ 0, 1 }));
    EXPECT_FALSE(mMesh.removeLeft());
    EXPECT_TRUE(isInDetour({ 0, 0 }));
}

TEST_F(NavMeshTest, aTileFinishedAfterItLeftIsNotTaken) {
    moveTo({ 0, 0 });
    put({ 5, 0 });
    mMesh.putEmpty({ 6, 0 });
    EXPECT_EQ(getTiles(), std::vector<TilePosition>());
    EXPECT_EQ(mMesh.getState({ 6, 0 }), TileState::Unknown);
    EXPECT_FALSE(isInDetour({ 5, 0 }));
}

/// **A tile that comes back before it was let go of takes its own place, and a mesh with no room makes it** from what
/// left: Detour refuses a second tile at a place and a sixth of five.
TEST_F(NavMeshTest, whatLeftMakesRoomForWhatComes) {
    const auto putAll = [&](const TilePosition& centre) {
        for (const TilePosition offset :
            { TilePosition(0, 0), TilePosition(1, 0), TilePosition(-1, 0), TilePosition(0, 1), TilePosition(0, -1) }) {
            put(centre + offset);
        }
    };
    moveTo({ 0, 0 });
    putAll({ 0, 0 });
    moveTo({ 10, 0 });
    moveTo({ 0, 0 });
    putAll({ 0, 0 });
    EXPECT_EQ(getTiles().size(), 5u);
    EXPECT_FALSE(mMesh.removeLeft()) << "each came back to its own place";

    moveTo({ 10, 0 });
    putAll({ 10, 0 });
    EXPECT_EQ(getTiles().size(), 5u);
    EXPECT_FALSE(mMesh.removeLeft()) << "all five made room";
    EXPECT_FALSE(isInDetour({ 0, 0 }));
    EXPECT_TRUE(isInDetour({ 10, 0 }));
}
} // namespace
} // namespace Nav
