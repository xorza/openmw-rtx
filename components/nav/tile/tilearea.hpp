#pragma once

#include <cstdint>

#include "tileposition.hpp"
#include "tilerange.hpp"

namespace Nav {
/// The radius of a circle of tiles, by the square of it, which is a whole number.
struct TileReach {
    std::int32_t mSquared = 0;

    /// The widest whose circle holds at most `tilesMost` tiles: as many as a mesh has room for, and never one more.
    static TileReach holdingAtMost(std::int32_t tilesMost);

    /// The most tiles from the centre along one axis.
    std::int32_t getTiles() const;

    friend bool operator==(const TileReach& lhs, const TileReach& rhs) = default;
};

/// The tiles wanted: a circle round the player, cut to what is loaded.
struct TileArea {
    TilePosition mCentre{};
    TileReach mReach;
    TileRange mLoaded{};

    bool contains(const TilePosition& tile) const;

    /// The box its tiles lie in.
    TileRange getRange() const;

    friend bool operator==(const TileArea& lhs, const TileArea& rhs) = default;
};

/// The square of the straight line between two tiles, exact however far they lie apart.
std::int64_t getSquaredDistance(const TilePosition& lhs, const TilePosition& rhs);
} // namespace Nav
