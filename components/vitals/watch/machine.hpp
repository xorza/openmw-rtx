#pragma once

#include <chrono>
#include <optional>

#include <components/vitals/figure.hpp>
#include <components/vitals/flag.hpp>

namespace Vitals {
class Board;

/// What could run stood still for the machine: no memory, a busy disk, or no CPU free.
inline constexpr Flag sMachineStalled{ .mName = "machine-stalled", .mWeight = Weight::Sign };

/// **What the whole machine waits for**, every program's share among it: a frame stalled there is the machine's reclaim
/// or swap, and no part of the game knows of it. A system that does not say a figure has none on the board.
class Machine {
public:
    explicit Machine(Board& board);

    void read(std::chrono::steady_clock::time_point now);

private:
    /// Each of the first three is the share of the time in which something stood stalled.
    struct Stalls {
        explicit Stalls(Board& board);

        Figure mMemory;
        Figure mStorage;
        Figure mCpu;
        Figure mSwappedIn;
        Figure mSwappedOut;
    };

    std::optional<Stalls> mStalls;
    std::optional<Figure> mOnBattery;
    std::optional<Figure> mHeldBack;
    std::optional<std::chrono::steady_clock::time_point> mPowerRead;
};
} // namespace Vitals
