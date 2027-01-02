#pragma once

#include <chrono>
#include <cstdint>
#include <optional>

#include <components/common/locking/mutex.hpp>
#include <components/vitals/figure.hpp>
#include <components/vitals/flag.hpp>

#include "systemsampler.hpp"
#include "systemshare.hpp"

namespace Vitals {
class Board;
}

namespace Resource {
class CacheBudget;

/// Little of the system's memory left, and next to none, which the system may end the game for.
inline constexpr Vitals::Flag sMemoryLow{ .mName = "memory-low", .mWeight = Vitals::Weight::Sign };
inline constexpr Vitals::Flag sMemoryOut{ .mName = "memory-out", .mWeight = Vitals::Weight::Cost };

/// The caches load what they just let go: they hold less than what is in use needs.
inline constexpr Vitals::Flag sCacheThrash{ .mName = "cache-thrash", .mWeight = Vitals::Weight::Sign };

/// **One sampler of the system's memory for everything that budgets by it** (`docs/memory.md`, "The
/// budget is derived every second"): each tick destroys what the caches evicted, takes one reading
/// (`SystemSampler`), derives from it both the device's bound on a device whose memory is the system's
/// (`SystemShare`) and the caches' budget less what the device claims, and evicts to it. The device's figure reaches it
/// as one its renderer posts once a frame, and its bound goes back the same way. A tick is its owner's thread's
/// (`ResourceSystem`); the posts and the reads are any thread's. **It writes the memory's figures of the vitals**, the
/// caches' among them, as it reads them every second already.
class MemoryArbiter {
public:
    /// How often its owner ticks it.
    static constexpr std::chrono::seconds sPeriod{ 1 };

    /// @param sources where the system's memory and the heap's are read (`SystemSampler::Sources`).
    MemoryArbiter(Vitals::Board& board, CacheBudget& budget, SystemSampler::Sources sources);
    ~MemoryArbiter() = default;

    MemoryArbiter(const MemoryArbiter&) = delete;
    MemoryArbiter& operator=(const MemoryArbiter&) = delete;

    /// What the device whose memory is the system's holds now, nothing for a device of its own memory. Any thread,
    /// once a frame.
    void postDeviceHeld(std::optional<std::uint64_t> held);

    /// What that device is held to, the share's average bound: nothing before a tick read it held something.
    std::optional<std::uint64_t> getDeviceBound() const;

    /// What the system left the process at the last tick, nothing before one or where it states none.
    std::optional<std::uint64_t> getAvailable() const;

    /// One tick at `now`: what the caches evicted destroyed before the system is read, since an evicted value
    /// still alive is in no term of the budget; then the reading, carried by what the caches destroyed and took
    /// in since the last (`CacheBudget::takeFlows`); then `take`. How long the read took is kept
    /// (`takeSlowestRead`). Its owner's thread alone.
    void tick(std::chrono::steady_clock::time_point now);

    /// The slowest read of the system since the last ask: the heap's report walks every arena under its locks
    /// (`Platform::heapHeld`), which every thread that allocates meanwhile waits on.
    std::chrono::nanoseconds takeSlowestRead();

    /// The device's share and the caches' budget from `reading`, and the caches evicted to it.
    void take(const SystemReading& reading);

private:
    /// The memory's figures, each in bytes but the last.
    struct Figures {
        explicit Figures(Vitals::Board& board);

        Vitals::Figure mAvailable;
        Vitals::Figure mGame;
        Vitals::Figure mHeapFree;
        Vitals::Figure mCaches;
        Vitals::Figure mBudget;
        Vitals::Figure mReloaded;
    };

    CacheBudget& mBudget;
    Figures mFigures;

    /// The ticking thread's alone.
    SystemSampler mSampler;

    /// Under it: what the device posted, its share, and the last reading's figure and moment.
    mutable Mutex mMutex{ "memory arbiter" };
    std::optional<std::uint64_t> mDeviceHeld;
    SystemShare mShare;
    std::optional<std::uint64_t> mAvailable;
    std::optional<std::chrono::steady_clock::time_point> mLastAt;
    std::chrono::nanoseconds mSlowestRead{};
};
} // namespace Resource
