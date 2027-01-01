#pragma once

#include <thread>
#include <utility>

namespace Threads {
class ThreadSystem;

/// A thread started by a `ThreadSystem`: stopped and joined as it goes or is assigned over. Move-only. Nothing else can
/// make one that runs.
class Thread {
public:
    Thread() = default;

    bool isStarted() const { return mThread.joinable(); }

    /// Asks it to stop and does not wait for it.
    void requestStop() { mThread.request_stop(); }

private:
    friend class ThreadSystem;

    explicit Thread(std::jthread&& thread)
        : mThread(std::move(thread)) {}

    std::jthread mThread;
};
} // namespace Threads
