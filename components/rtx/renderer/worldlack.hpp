#pragma once

#include <algorithm>
#include <cstdint>

#include "missingdemanded.hpp"

namespace Rtx
{
    /// **What a frame lacked of the whole world**: the cells its band had still to stand, the demanded content standing
    /// nothing, and whether content arrived on its hand-over. One record and one rule over it for the game's frame
    /// report, a stop's wait and a tour's coverage, each of which held the three apart and wrote the rule again.
    struct WorldLack
    {
        std::uint32_t mCellsToStand = 0;
        MissingDemanded mMissing{};

        /// The hand-over brought something to the device (`SceneUpload::Kind`), which a still world's does not.
        bool mArriving = false;

        /// Every cell and everything demanded was drawn: what a player saw whole.
        constexpr bool lacksNothing() const { return mCellsToStand == 0 && mMissing.total() == 0; }

        /// And nothing arrived, so the frame after draws what this one drew: what a stop measures after.
        constexpr bool isWhole() const { return lacksNothing() && !mArriving; }

        /// The most of each count the two lacked, arriving where either was.
        friend constexpr WorldLack most(const WorldLack& left, const WorldLack& right)
        {
            return WorldLack{ .mCellsToStand = std::max(left.mCellsToStand, right.mCellsToStand),
                .mMissing = most(left.mMissing, right.mMissing),
                .mArriving = left.mArriving || right.mArriving };
        }

        bool operator==(const WorldLack& other) const = default;
    };
}
