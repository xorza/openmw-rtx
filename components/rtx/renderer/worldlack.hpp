#pragma once

#include <algorithm>
#include <cstdint>

#include <components/rtx/residency/missingresidents.hpp>

namespace Rtx
{
    /// **What a frame lacked of the whole world**: the cells its band had still to stand, the shown content standing
    /// nothing, what of it the feed deferred, and whether content arrived on its hand-over. One record and one rule
    /// over it for the game's frame report, a stop's wait and a tour's coverage, each of which held the three apart and
    /// wrote the rule again.
    struct WorldLack
    {
        std::uint32_t mCellsToStand = 0;
        MissingResidents mMissing{};

        /// Shown textures the feed deferred that stand nothing (`SceneLack::mDeferredTextures`): a stand-in drawn,
        /// which a frame's report and a stop's wait count, and a change of cells leaves at nought, since no wait of its
        /// brings memory.
        std::uint32_t mDeferred = 0;

        /// The hand-over brought something to the device (`SceneUpload::Kind`), which a still world's does not.
        bool mArriving = false;

        /// Every cell and everything shown was drawn: what a player saw whole.
        constexpr bool lacksNothing() const { return mCellsToStand == 0 && mMissing.total() == 0 && mDeferred == 0; }

        /// The shown textures that stood nothing, whose stand-in the frame drew.
        constexpr std::uint32_t standIns() const { return mMissing.textures() + mDeferred; }

        /// And nothing arrived, so the frame after draws what this one drew: what a stop measures after.
        constexpr bool isWhole() const { return lacksNothing() && !mArriving; }

        /// The most of each count the two lacked, arriving where either was.
        friend constexpr WorldLack most(const WorldLack& left, const WorldLack& right)
        {
            return WorldLack{ .mCellsToStand = std::max(left.mCellsToStand, right.mCellsToStand),
                .mMissing = most(left.mMissing, right.mMissing),
                .mDeferred = std::max(left.mDeferred, right.mDeferred),
                .mArriving = left.mArriving || right.mArriving };
        }

        bool operator==(const WorldLack& other) const = default;
    };
}
