#include "tilearea.hpp"

#include <cmath>
#include <cstdint>

namespace Nav {
namespace {
/// How many tiles lie within `reach` of one, that one among them.
std::int64_t countTiles(const TileReach& reach) {
    const std::int32_t side = reach.getTiles();
    std::int64_t count = 0;
    for (std::int32_t x = -side; x <= side; ++x) {
        count += 2 * std::int64_t{ TileReach{ .mSquared = reach.mSquared - x * x }.getTiles() } + 1;
    }
    return count;
}
} // namespace

TileReach TileReach::holdingAtMost(const std::int32_t tilesMost) {
    TileReach reach;
    while (countTiles(TileReach{ .mSquared = reach.mSquared + 1 }) <= tilesMost) {
        ++reach.mSquared;
    }
    return reach;
}

std::int32_t TileReach::getTiles() const {
    return static_cast<std::int32_t>(std::sqrt(static_cast<double>(mSquared)));
}

bool TileArea::contains(const TilePosition& tile) const {
    return mLoaded.contains(tile) && getSquaredDistance(mCentre, tile) <= mReach.mSquared;
}

TileRange TileArea::getRange() const {
    const std::int32_t tiles = mReach.getTiles();
    return getIntersection(
        mLoaded,
        TileRange{
            .mBegin = mCentre - TilePosition(tiles, tiles), .mEnd = mCentre + TilePosition(tiles + 1, tiles + 1) }
    );
}

std::int64_t getSquaredDistance(const TilePosition& lhs, const TilePosition& rhs) {
    const std::int64_t x = std::int64_t{ lhs.x() } - rhs.x();
    const std::int64_t y = std::int64_t{ lhs.y() } - rhs.y();
    return x * x + y * y;
}
} // namespace Nav
