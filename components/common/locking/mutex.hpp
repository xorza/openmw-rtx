#pragma once

#include <atomic>
#include <mutex>
#include <shared_mutex>
#include <type_traits>

#include <components/common/language/asserts.hpp>
#include <components/common/vitals/deed.hpp>
#include <components/common/vitals/heldlocks.hpp>
#include <components/common/vitals/label.hpp>
#include <components/common/vitals/threadvitals.hpp>

namespace Common {
class Condition;

/// **A standard mutex with a name** (`docs/architecture.md`, "Threads"), locked through the standard's own guards and
/// standing beside the data it guards. Every lock of the game is one.
///
/// **It knows its holder from the lock to the unlock**, and a wait for it is noted with who that was
/// (`docs/vitals.md`). It is tried first and the clock is read only where it was taken, so one that nobody waits for
/// costs a store more. Where asserts are on, the order that locks are taken in is checked (`LockOrder`). Held by
/// readers it knows no one, and so does one that its holder may take again.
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
        noteWanted();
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
        noteWanted();
        if (!mHeld.try_lock_shared()) {
            const Stretch waited(Doing::Lock, mName, mHolder.load(std::memory_order_relaxed));
            mHeld.lock_shared();
        }
        noteKept();
    }

    bool try_lock_shared()
        requires requires(Held& held) { held.try_lock_shared(); }
    {
        if (!mHeld.try_lock_shared()) {
            return false;
        }
        noteKept();
        return true;
    }

    void unlock_shared()
        requires requires(Held& held) { held.unlock_shared(); }
    {
        noteDropped();
        mHeld.unlock_shared();
    }

private:
    friend class Condition;

    static constexpr bool sMayTakeAgain = std::is_same_v<Held, std::recursive_mutex>;

    void noteHeld() {
        noteKept();
        if constexpr (!sMayTakeAgain) {
            mHolder.store(ThreadVitals::slotOfThisThread(), std::memory_order_relaxed);
        }
    }

    void noteFree() {
        noteDropped();
        if constexpr (!sMayTakeAgain) {
            mHolder.store(nullptr, std::memory_order_relaxed);
        }
    }

    // What this thread holds, for the order of the locks, where asserts are on.
    void noteWanted() const {
        if (HeldLocks* const held = heldLocks()) {
            held->want(this, mName, sMayTakeAgain ? Takes::Again : Takes::Once);
        }
    }

    void noteKept() const {
        if (HeldLocks* const held = heldLocks()) {
            held->hold(this, mName);
        }
    }

    void noteDropped() const {
        if (HeldLocks* const held = heldLocks()) {
            held->drop(this);
        }
    }

    static HeldLocks* heldLocks() {
        if constexpr (sAssertsOn) {
            ThreadVitals* const vitals = ThreadVitals::ofThisThread();
            return vitals != nullptr ? &vitals->getHeldLocks() : nullptr;
        } else {
            return nullptr;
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
