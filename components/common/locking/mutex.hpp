#pragma once

#include <mutex>
#include <shared_mutex>

#include <components/common/vitals/label.hpp>

namespace Common {
class Condition;

/// **A standard mutex with a name** (`docs/architecture.md`, "Threads"), locked through the standard's own guards and
/// standing beside the data it guards. Every lock of the game is one.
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
    void lock() { mHeld.lock(); }

    bool try_lock() { return mHeld.try_lock(); }

    void unlock() { mHeld.unlock(); }

    void lock_shared()
        requires requires(Held& held) { held.lock_shared(); }
    {
        mHeld.lock_shared();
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

    Held mHeld;
    Label mName;
};

using Mutex = NamedMutex<std::mutex>;
using SharedMutex = NamedMutex<std::shared_mutex>;
using RecursiveMutex = NamedMutex<std::recursive_mutex>;
} // namespace Common

using Common::Mutex;
using Common::NamedMutex;
using Common::RecursiveMutex;
using Common::SharedMutex;
