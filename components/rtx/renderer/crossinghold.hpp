#pragma once

#include <cstdint>

#include "worldlack.hpp"

namespace Rtx
{
    /// **What one crossing's hold came to**: a change of cells holds the game until what it waits for stands
    /// (`MWRender::RtxRenderer::standWhole`), and this is how long, for what, and how much of it the game's own rule
    /// asks. A tour holds the whole drawn reach where the game holds what is near, so its figure is not the player's
    /// until the near share is read beside it.
    struct CrossingHold
    {
        /// How long the game was held.
        double mMs = 0.0;

        /// How long until nothing near was lacking, the cells the game stands for itself and what they show
        /// (`HoldTier::Near`): the whole hold where the near stood last, as it does where that is the tier held, and
        /// nought where nothing near was lacking at its first covered frame.
        double mNearMs = 0.0;

        /// The covered frames it took, the first among them.
        std::uint32_t mCovers = 0;

        /// What its first covered frame lacked of the tier held: the cells to show, the residents standing nothing,
        /// and whether the hand-over did more than place where the whole reach is held. And what it lacked of what
        /// is near, the same where that is the tier held.
        WorldLack mLacked{};
        WorldLack mNearLacked{};
    };
}
