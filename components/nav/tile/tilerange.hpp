#pragma once

#include <algorithm>

#include "tileposition.hpp"

namespace Nav {
/// The tiles from `mBegin` up to `mEnd`, which is past the last on both axes.
struct TileRange {
    TilePosition mBegin{};
    TilePosition mEnd{};

    bool contains(const TilePosition& tile) const {
        return mBegin.x() <= tile.x() && tile.x() < mEnd.x() && mBegin.y() <= tile.y() && tile.y() < mEnd.y();
    }

    bool isEmpty() const { return mEnd.x() <= mBegin.x() || mEnd.y() <= mBegin.y(); }

    friend bool operator==(const TileRange& lhs, const TileRange& rhs) {
        return lhs.mBegin == rhs.mBegin && lhs.mEnd == rhs.mEnd;
    }
};

/// The tiles in both, which are none where the two do not meet.
inline TileRange getIntersection(const TileRange& a, const TileRange& b) {
    return TileRange{
        .mBegin = TilePosition(std::max(a.mBegin.x(), b.mBegin.x()), std::max(a.mBegin.y(), b.mBegin.y())),
        .mEnd = TilePosition(std::min(a.mEnd.x(), b.mEnd.x()), std::min(a.mEnd.y(), b.mEnd.y())),
    };
}

/// The least range that holds both.
inline TileRange getUnion(const TileRange& a, const TileRange& b) {
    if (a.isEmpty()) {
        return b;
    }
    if (b.isEmpty()) {
        return a;
    }
    return TileRange{
        .mBegin = TilePosition(std::min(a.mBegin.x(), b.mBegin.x()), std::min(a.mBegin.y(), b.mBegin.y())),
        .mEnd = TilePosition(std::max(a.mEnd.x(), b.mEnd.x()), std::max(a.mEnd.y(), b.mEnd.y())),
    };
}
} // namespace Nav
