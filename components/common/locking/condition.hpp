#pragma once

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <optional>

#include <components/common/vitals/deed.hpp>
#include <components/common/vitals/label.hpp>
#include <components/common/vitals/threadslot.hpp>
#include <components/common/vitals/threadvitals.hpp>

#include "mutex.hpp"

namespace Common {
/// **`std::condition_variable` over a `Mutex`, which is told what a wait is for**: a wake with nothing ready goes back
/// to waiting, as the system may wake a wait for no reason. Of its own and not `std::condition_variable_any`, which
/// takes any lock and [may be slower](https://en.cppreference.com/w/cpp/thread/condition_variable_any): that one stays
/// where a wait ends by a stop token, which it alone can do.
///
/// A wait that did wait is noted under the lock's name, with the kind of thread that gave the word, and the lock has no
/// holder while it lasts.
class Condition {
public:
    /// Until `ready`, which is asked under the lock.
    template <class Ready>
    void wait(std::unique_lock<Mutex>& lock, Ready ready) {
        if (ready()) {
            return;
        }
        Lent lent(lock, mToldBy);
        do {
            mWoken.wait(lent.mLock);
        } while (!ready());
    }

    /// Whether it was `ready` before `deadline`.
    template <class Ready>
    bool waitUntil(std::unique_lock<Mutex>& lock, const std::chrono::steady_clock::time_point deadline, Ready ready) {
        if (ready()) {
            return true;
        }
        Lent lent(lock, mToldBy);
        do {
            if (mWoken.wait_until(lent.mLock, deadline) == std::cv_status::timeout) {
                return ready();
            }
        } while (!ready());
        return true;
    }

    /// Until a notify, `deadline` where there is one, or nothing at all: only for a loop that asks again what to do.
    void waitForAny(
        std::unique_lock<Mutex>& lock,
        const std::optional<std::chrono::steady_clock::time_point> deadline
    ) {
        Lent lent(lock, mToldBy);
        if (deadline.has_value()) {
            mWoken.wait_until(lent.mLock, *deadline);
        } else {
            mWoken.wait(lent.mLock);
        }
    }

    void notifyOne() {
        noteTold();
        mWoken.notify_one();
    }

    void notifyAll() {
        noteTold();
        mWoken.notify_all();
    }

private:
    void noteTold() {
        const ThreadSlot* const slot = ThreadVitals::slotOfThisThread();
        mToldBy.store(slot != nullptr ? slot->getRole() : sNobody, std::memory_order_relaxed);
    }

    static constexpr Label sNobody{ "" };

    /// `lock`'s own mutex under the one lock the standard's condition takes, and left locked for `lock` to unlock, also
    /// where what is waited for throws.
    struct Lent {
        Lent(const std::unique_lock<Mutex>& lock, const std::atomic<Label>& toldBy)
            : mMutex(*lock.mutex())
            , mToldBy(toldBy)
            , mWaited(Doing::Wait, mMutex.getName())
            , mLock(mMutex.mHeld, std::adopt_lock) {
            mMutex.noteFree();
            // Taken again at the end, under whatever else this thread holds.
            mMutex.noteWanted();
        }

        ~Lent() {
            mMutex.noteHeld();
            mLock.release();
            if (const Label by = mToldBy.load(std::memory_order_relaxed); !by.getText().empty()) {
                mWaited.setBy(by);
            }
        }

        Lent(const Lent&) = delete;
        Lent& operator=(const Lent&) = delete;

        Mutex& mMutex;
        const std::atomic<Label>& mToldBy;
        Stretch mWaited;
        std::unique_lock<std::mutex> mLock;
    };

    std::condition_variable mWoken;
    std::atomic<Label> mToldBy{ sNobody };
};
} // namespace Common

using Common::Condition;
