#include "threadslot.hpp"

#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <ratio>
#include <type_traits>

#include "label.hpp"

namespace Common {
namespace {
// The process's own: a lock names a slot, and the crash monitor reads them all, whatever became of the threads.
constinit std::array<ThreadSlot, ThreadSlot::sMost> sSlots{};

static_assert(std::is_same_v<std::chrono::steady_clock::period, std::nano>, "a slot holds the clock's own ticks");
} // namespace

ThreadSlot* ThreadSlot::take(const Label role) {
    for (ThreadSlot& slot : sSlots) {
        bool taken = false;
        if (slot.mTaken.compare_exchange_strong(taken, true, std::memory_order_acquire)) {
            slot.mRole.store(role, std::memory_order_relaxed);
            slot.mIdle.store(false, std::memory_order_relaxed);
            return &slot;
        }
    }
    return nullptr;
}

std::chrono::nanoseconds ThreadSlot::timeInCalls(const std::chrono::steady_clock::time_point now) const {
    const std::int64_t began = mCallBegan.load(std::memory_order_relaxed);
    const std::int64_t standing = began == 0 ? 0 : now.time_since_epoch().count() - began;
    return std::chrono::nanoseconds(mInCalls.load(std::memory_order_relaxed) + standing);
}
} // namespace Common
