#pragma once

#include <cstdint>

#include "keyedge.hpp"

namespace RtxTool {
/// What the clock keys ask of one frame.
struct ClockPress {
    /// `/`: stops the clock, or runs it again.
    bool mPause = false;

    /// `.` and `,`: how many powers of two faster, or slower where negative.
    std::int32_t mSpeedSteps = 0;

    /// Insert and Delete: how many days on, or back where negative.
    std::int32_t mDays = 0;

    /// Page Up and Page Down, while held: 1 runs the time on, -1 back, and nought is neither or both.
    std::int32_t mRuns = 0;

    /// Whether the time ran under a held key up to the last frame, and does no more.
    bool mLetGo = false;
};

/// The keys that turn a window's clock, read off SDL's own key state as `SkyKeys` reads the weather's: every one
/// unbound in the game's defaults.
class ClockKeys {
public:
    /// Before a frame is stepped: what the keys ask for since the last call.
    ClockPress listen();

private:
    KeyEdge mPause;
    KeyEdge mSlower;
    KeyEdge mFaster;
    KeyEdge mDayOn;
    KeyEdge mDayBack;

    /// The last frame's `ClockPress::mRuns`.
    std::int32_t mRan = 0;
};
} // namespace RtxTool
