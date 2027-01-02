#pragma once

namespace MWWorld {
/// What passes for the whole world at once and not frame by frame: the hours everyone rests while the player does, and
/// the seconds a magic item charges meanwhile.
struct IdleTime {
    double mRestedHours = 0;
    double mRechargedSeconds = 0;
};
} // namespace MWWorld
