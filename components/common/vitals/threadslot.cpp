#include "threadslot.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <ratio>
#include <span>
#include <string_view>
#include <type_traits>

#include <components/common/text/cut.hpp>

#include "deed.hpp"
#include "label.hpp"
#include "threadstand.hpp"

namespace Common {
namespace {
// The process's own: a lock names a slot, and the crash monitor reads them all, whatever became of the threads.
constinit std::array<ThreadSlot, ThreadSlot::sMost> sSlots{};

// Apart from the slots, as the crash monitor is handed these bytes. Each is its slot's.
constinit std::array<ThreadStand, ThreadSlot::sMost> sStands{};

ThreadStand& standOf(const ThreadSlot& slot) {
    return sStands[static_cast<std::size_t>(&slot - sSlots.data())];
}

template <std::size_t room>
void write(char (&into)[room], const std::string_view text) {
    const std::string_view kept = cutText(text, room - 1);
    *std::ranges::copy(kept, into).out = '\0';
}

// The reader is another process, which stops this one first, so what matters is the order in which one thread writes.
void setSince(ThreadStand& stand, const std::int64_t since) {
    std::atomic_ref(stand.mSince).store(since, std::memory_order_release);
    std::atomic_signal_fence(std::memory_order_seq_cst);
}

static_assert(std::is_same_v<std::chrono::steady_clock::period, std::nano>, "a slot holds the clock's own ticks");
} // namespace

ThreadSlot* ThreadSlot::take(const Label role, const std::uint64_t thread) {
    for (ThreadSlot& slot : sSlots) {
        bool taken = false;
        if (slot.mTaken.compare_exchange_strong(taken, true, std::memory_order_acquire)) {
            slot.mRole.store(role, std::memory_order_relaxed);
            slot.mIdle.store(false, std::memory_order_relaxed);
            ThreadStand& stand = standOf(slot);
            setSince(stand, 0);
            write(stand.mRole, role.getText());
            stand.mIsIdle = false;
            std::atomic_ref(stand.mThread).store(thread, std::memory_order_relaxed);
            return &slot;
        }
    }
    return nullptr;
}

void ThreadSlot::giveBack() {
    std::atomic_ref(standOf(*this).mThread).store(0, std::memory_order_relaxed);
    mTaken.store(false, std::memory_order_release);
}

void ThreadSlot::setIdle() {
    mIdle.store(true, std::memory_order_relaxed);
    standOf(*this).mIsIdle = true;
}

void ThreadSlot::stand(const Deed& deed, const ThreadSlot* const on) {
    ThreadStand& stand = standOf(*this);
    setSince(stand, 0);
    stand.mDoing = deed.mDoing;
    stand.mByThread = on != nullptr ? std::atomic_ref(standOf(*on).mThread).load(std::memory_order_relaxed) : 0;
    write(stand.mWhat, deed.mLabel.getText());
    write(stand.mBy, deed.mBy.has_value() ? deed.mBy->getText() : std::string_view());
    setSince(stand, deed.mBegan.time_since_epoch().count());
}

void ThreadSlot::standInNothing() {
    setSince(standOf(*this), 0);
}

std::span<const std::byte> threadStands() {
    return std::as_bytes(std::span(sStands));
}

std::chrono::nanoseconds ThreadSlot::timeInCalls(const std::chrono::steady_clock::time_point now) const {
    const std::int64_t began = mCallBegan.load(std::memory_order_relaxed);
    const std::int64_t standing = began == 0 ? 0 : now.time_since_epoch().count() - began;
    return std::chrono::nanoseconds(mInCalls.load(std::memory_order_relaxed) + standing);
}
} // namespace Common
