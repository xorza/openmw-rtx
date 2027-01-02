#pragma once

#include <chrono>
#include <condition_variable>
#include <mutex>
#include <optional>
#include <utility>

#include "mutex.hpp"

namespace Common {
/// **`std::condition_variable` over a `Mutex`, which is told what a wait is for**: a wake with nothing ready goes back
/// to waiting, as the system may wake a wait for no reason. Of its own and not `std::condition_variable_any`, which
/// takes any lock and [may be slower](https://en.cppreference.com/w/cpp/thread/condition_variable_any): that one stays
/// where a wait ends by a stop token, which it alone can do.
class Condition {
public:
    /// Until `ready`, which is asked under the lock.
    template <class Ready>
    void wait(std::unique_lock<Mutex>& lock, Ready ready) {
        Lent lent(lock);
        mWoken.wait(lent.mLock, std::move(ready));
    }

    /// Whether it was `ready` before `deadline`.
    template <class Ready>
    bool waitUntil(std::unique_lock<Mutex>& lock, const std::chrono::steady_clock::time_point deadline, Ready ready) {
        Lent lent(lock);
        return mWoken.wait_until(lent.mLock, deadline, std::move(ready));
    }

    /// Until a notify, `deadline` where there is one, or nothing at all: only for a loop that asks again what to do.
    void waitForAny(
        std::unique_lock<Mutex>& lock,
        const std::optional<std::chrono::steady_clock::time_point> deadline
    ) {
        Lent lent(lock);
        if (deadline.has_value()) {
            mWoken.wait_until(lent.mLock, *deadline);
        } else {
            mWoken.wait(lent.mLock);
        }
    }

    void notifyOne() { mWoken.notify_one(); }

    void notifyAll() { mWoken.notify_all(); }

private:
    /// `lock`'s own mutex under the one lock the standard's condition takes, and left locked for `lock` to unlock, also
    /// where what is waited for throws.
    struct Lent {
        explicit Lent(const std::unique_lock<Mutex>& lock)
            : mLock(lock.mutex()->mHeld, std::adopt_lock) {}

        ~Lent() { mLock.release(); }

        Lent(const Lent&) = delete;
        Lent& operator=(const Lent&) = delete;

        std::unique_lock<std::mutex> mLock;
    };

    std::condition_variable mWoken;
};
} // namespace Common

using Common::Condition;
