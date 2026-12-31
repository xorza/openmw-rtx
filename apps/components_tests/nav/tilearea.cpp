#include <cstdint>

#include <gtest/gtest.h>

#include <components/nav/tile/settingsutils.hpp>
#include <components/nav/tile/tilearea.hpp>
#include <components/nav/tile/tilebounds.hpp>
#include <components/nav/tile/tilerange.hpp>
#include <components/nav/tile/tilewindow.hpp>

#include "settings.hpp"

namespace Nav {
namespace {
TileRange makeRange(
    const std::int32_t beginX,
    const std::int32_t beginY,
    const std::int32_t endX,
    const std::int32_t endY
) {
    return TileRange{ .mBegin = TilePosition(beginX, beginY), .mEnd = TilePosition(endX, endY) };
}

/// **A circle never holds more tiles than were allowed, and one a step wider would.** Its tiles by the square of its
/// radius: 1, 5, 9 and 13 up to 4, 21 from 5.
TEST(NavTileAreaTest, aCircleIsTheWidestThatHoldsAtMostSoManyTiles) {
    const struct {
        std::int32_t mTiles;
        std::int32_t mSquared;
        std::int32_t mReach;
    } cases[] = { { 1, 0, 0 }, { 4, 0, 0 }, { 5, 1, 1 }, { 8, 1, 1 }, { 9, 3, 1 }, { 13, 4, 2 }, { 20, 4, 2 },
        { 21, 7, 2 }, { 1024, 324, 18 } };

    for (const auto& [tiles, squared, reach] : cases) {
        SCOPED_TRACE(tiles);
        EXPECT_EQ(TileReach::holdingAtMost(tiles).mSquared, squared);
        EXPECT_EQ(TileReach::holdingAtMost(tiles).getTiles(), reach);
    }
}

TEST(NavTileAreaTest, anAreaIsACircleCutToWhatIsLoaded) {
    const TileArea area{ .mCentre = { 3, -2 }, .mReach = { .mSquared = 4 }, .mLoaded = makeRange(2, -9, 9, 9) };
    EXPECT_EQ(area.getRange(), makeRange(2, -4, 6, 1));
    std::int32_t count = 0;
    for (std::int32_t x = -10; x < 10; ++x) {
        for (std::int32_t y = -10; y < 10; ++y) {
            count += area.contains(TilePosition(x, y)) ? 1 : 0;
        }
    }
    // 13 in the circle, less the one of its column 1, which is not loaded.
    EXPECT_EQ(count, 12);
    EXPECT_TRUE(area.contains(TilePosition(5, -2)));
    EXPECT_FALSE(area.contains(TilePosition(5, -1)));
    EXPECT_FALSE(area.contains(TilePosition(1, -2)));
}

TEST(NavTileAreaTest, twoTilesHoweverFarApartHaveAnExactDistance) {
    constexpr std::int32_t far = 1 << 30;
    EXPECT_EQ(getSquaredDistance(TilePosition(-far, 0), TilePosition(far, 1)), (std::int64_t{ 1 } << 62) + 1);
}

/// **A tile of the area has a slot no other tile of it has, wherever the area lies**, and keeps it as the area moves.
TEST(NavTileAreaTest, eachTileOfAnAreaHasASlotOfItsOwn) {
    const TileReach reach = TileReach::holdingAtMost(1024);
    TileWindow<TilePosition> window(reach);
    for (const TilePosition centre : { TilePosition(0, 0), TilePosition(-1000, 7), TilePosition(-19, -37) }) {
        const TileArea area{ .mCentre = centre, .mReach = reach, .mLoaded = makeRange(-2000, -2000, 2000, 2000) };
        const TileRange range = area.getRange();
        for (const bool writes : { true, false }) {
            for (std::int32_t x = range.mBegin.x(); x < range.mEnd.x(); ++x) {
                for (std::int32_t y = range.mBegin.y(); y < range.mEnd.y(); ++y) {
                    const TilePosition tile(x, y);
                    if (writes) {
                        window.at(tile) = tile;
                    } else {
                        ASSERT_EQ(window.at(tile), tile);
                    }
                }
            }
        }
    }
}

TEST(NavTileRangeTest, rangesMeetAndJoin) {
    const TileRange one = makeRange(0, 0, 3, 3);
    const TileRange other = makeRange(2, -1, 5, 2);
    const TileRange apart = makeRange(7, 7, 8, 8);
    const TileRange none;
    EXPECT_EQ(getIntersection(one, other), makeRange(2, 0, 3, 2));
    EXPECT_TRUE(getIntersection(one, apart).isEmpty());
    EXPECT_EQ(getUnion(one, other), makeRange(0, -1, 5, 3));
    EXPECT_EQ(getUnion(one, none), one);
    EXPECT_EQ(getUnion(none, one), one);
    EXPECT_TRUE(none.isEmpty());
    EXPECT_TRUE(one.contains(TilePosition(2, 2)));
    EXPECT_FALSE(one.contains(TilePosition(3, 2)));
}

/// A tile is 64 voxels of 0.2 over a scale of 0.017647: 725.33 units to a side, and its border 16 of them, 181.33.
TEST(NavTileRangeTest, whatReachesATilesBorderIsPartOfIt) {
    const BuildSettings settings = Tests::makeSettings().mRecast;

    const struct {
        const char* mName = nullptr;
        TileBounds mBounds;
        TileRange mTiles;
    } cases[] = {
        { "inside one", { { 200, 200 }, { 500, 500 } }, makeRange(0, 0, 1, 1) },
        { "near its lower x", { { 180, 200 }, { 500, 500 } }, makeRange(-1, 0, 1, 1) },
        { "near its upper y", { { 200, 200 }, { 500, 545 } }, makeRange(0, 0, 1, 2) },
        { "below nought", { { -500, -500 }, { -200, -200 } }, makeRange(-1, -1, 0, 0) },
        { "over two", { { 200, 200 }, { 1000, 500 } }, makeRange(0, 0, 2, 1) },
    };

    for (const auto& [name, bounds, tiles] : cases) {
        EXPECT_EQ(getTilesReaching(settings, bounds), tiles) << name;
    }
}

/// **Each tile has one cell its middle is in**: a cell is 8,192 units, 11.294 tiles, so the first has the tiles whose
/// middle, half past their number, is under that, the second goes on where it ended, and the one below nought ends
/// where the first began. A tile whose middle lies on the edge is the upper one's.
TEST(NavTileRangeTest, cellsShareTheTilesByTheirMiddle) {
    const BuildSettings settings = Tests::makeSettings().mRecast;
    const auto getOfCells = [&](const float from, const float to) {
        return getTilesCentredIn(settings, { { from * 8192, 0 }, { to * 8192, 8192 } });
    };
    EXPECT_EQ(getOfCells(0, 1), makeRange(0, 0, 11, 11));
    EXPECT_EQ(getOfCells(1, 2), makeRange(11, 0, 23, 11));
    EXPECT_EQ(getOfCells(-1, 0), makeRange(-11, 0, 0, 11));

    BuildSettings whole = settings;
    whole.mRecastScaleFactor = 1;
    whole.mCellSize = 1;
    EXPECT_EQ(getTilesCentredIn(whole, { { 0, 0 }, { 32, 96 } }), makeRange(0, 0, 0, 1));
    EXPECT_EQ(getTilesCentredIn(whole, { { 32, 96 }, { 33, 97 } }), makeRange(0, 1, 1, 2));
}
} // namespace
} // namespace Nav
