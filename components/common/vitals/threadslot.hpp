#pragma once

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>

#include "label.hpp"

namespace Common {
struct Deed;

/// **What a thread is at now, for other threads to read**: who it is, whether it runs only where nothing else wants a
/// CPU, and how long it stood in calls. In a table of the process's own, so one that a lock still names is there after
/// its thread has gone.
class ThreadSlot {
public:
    static constexpr std::size_t sMost = 128;

    /// A slot for the calling thread, of the kind `role` and with the system's id `thread`, or null where all are
    /// taken.
    static ThreadSlot* take(Label role, std::uint64_t thread);
    void giveBack();

    Label getRole() const { return mRole.load(std::memory_order_relaxed); }

    bool isIdle() const { return mIdle.load(std::memory_order_relaxed); }

    void setIdle();

    /// **What its thread stands in now**, for a report of a hang (`ThreadStand`), `on` the one that holds what it waits
    /// for; or nothing. Called by its own thread.
    void stand(const Deed& deed, const ThreadSlot* on);
    void standInNothing();

    void beginCall(const std::chrono::steady_clock::time_point now) {
        mCallBegan.store(now.time_since_epoch().count(), std::memory_order_relaxed);
    }

    void endCall(const std::chrono::nanoseconds took) {
        mInCalls.fetch_add(took.count(), std::memory_order_relaxed);
        mCallBegan.store(0, std::memory_order_relaxed);
    }

    /// How long its threads stood in calls so far, one it stands in now among them. Of two readings the difference is
    /// what lay between, give or take a call that ended as it was read.
    std::chrono::nanoseconds timeInCalls(std::chrono::steady_clock::time_point now) const;

private:
    std::atomic<bool> mTaken{ false };
    std::atomic<bool> mIdle{ false };
    std::atomic<Label> mRole{ Label("") };
    std::atomic<std::int64_t> mInCalls{ 0 };

    /// In the clock's nanoseconds, and nought where it stands in none.
    std::atomic<std::int64_t> mCallBegan{ 0 };
};
} // namespace Common
