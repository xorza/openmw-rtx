#pragma once

#include <atomic>
#include <mutex>
#include <shared_mutex>
#include <type_traits>

#include <components/common/vitals/deed.hpp>
#include <components/common/vitals/label.hpp>
#include <components/common/vitals/threadvitals.hpp>

namespace Common {
class Condition;

/// **A standard mutex with a name** (`docs/architecture.md`, "Threads"), locked through the standard's own guards and
/// standing beside the data it guards. Every lock of the game is one.
///
/// **It knows its holder from the lock to the unlock**, and a wait for it is noted with who that was
/// (`docs/vitals.md`). It is tried first and the clock is read only where it was taken, so one that nobody waits for
/// costs a store more. Held by readers it knows no one, and so does one that its holder may take again.
template <class Held>
class NamedMutex {
public:
    constexpr explicit NamedMutex(const Label name)
        : mName(name) {}

    ~NamedMutex() = default;
    NamedMutex(const NamedMutex&) = delete;
    NamedMutex& operator=(const NamedMutex&) = delete;

    constexpr Label getName() const { return mName; }

    // The standard's names, which its guards call.
    void lock() {
        if (!mHeld.try_lock()) {
            const Stretch waited(Doing::Lock, mName, mHolder.load(std::memory_order_relaxed));
            mHeld.lock();
        }
        noteHeld();
    }

    bool try_lock() {
        if (!mHeld.try_lock()) {
            return false;
        }
        noteHeld();
        return true;
    }

    void unlock() {
        noteFree();
        mHeld.unlock();
    }

    void lock_shared()
        requires requires(Held& held) { held.lock_shared(); }
    {
        if (!mHeld.try_lock_shared()) {
            const Stretch waited(Doing::Lock, mName, mHolder.load(std::memory_order_relaxed));
            mHeld.lock_shared();
        }
    }

    bool try_lock_shared()
        requires requires(Held& held) { held.try_lock_shared(); }
    {
        return mHeld.try_lock_shared();
    }

    void unlock_shared()
        requires requires(Held& held) { held.unlock_shared(); }
    {
        mHeld.unlock_shared();
    }

private:
    friend class Condition;

    void noteHeld() {
        if constexpr (!std::is_same_v<Held, std::recursive_mutex>) {
            mHolder.store(ThreadVitals::slotOfThisThread(), std::memory_order_relaxed);
        }
    }

    void noteFree() {
        if constexpr (!std::is_same_v<Held, std::recursive_mutex>) {
            mHolder.store(nullptr, std::memory_order_relaxed);
        }
    }

    Held mHeld;
    Label mName;
    std::atomic<const ThreadSlot*> mHolder{ nullptr };
};

using Mutex = NamedMutex<std::mutex>;
using SharedMutex = NamedMutex<std::shared_mutex>;
using RecursiveMutex = NamedMutex<std::recursive_mutex>;
} // namespace Common

using Common::Mutex;
using Common::NamedMutex;
using Common::RecursiveMutex;
using Common::SharedMutex;
