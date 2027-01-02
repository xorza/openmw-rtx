#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include "label.hpp"

namespace Common {
class LockOrder;

/// Whether a thread may take a lock that it holds.
enum class Takes : std::uint8_t { Once, Again };

/// **The locks one thread holds, in the order it took them**, which its `Common::NamedMutex`es tell where asserts are
/// on. An order that can hang is an assert before the lock is waited for, and so is a lock asked for twice.
class HeldLocks {
public:
    explicit HeldLocks(LockOrder& order)
        : mOrder(order) {}

    /// `lock` is about to be waited for. One that is only tried can't hang, and is told once it is `held`.
    void want(const void* lock, Label name, Takes takes);
    void hold(const void* lock, Label name);

    /// One held since before this stood is none of its own.
    void drop(const void* lock);

private:
    struct Held {
        const void* mLock = nullptr;
        Label mName = "";
    };

    LockOrder& mOrder;
    std::array<Held, 32> mHeld{};
    std::size_t mCount = 0;
};
} // namespace Common
