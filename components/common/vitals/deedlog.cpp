#include "deedlog.hpp"

#include <algorithm>
#include <atomic>
#include <cassert>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

#include "deed.hpp"
#include "label.hpp"

namespace Common {
namespace {
constexpr std::memory_order relaxed = std::memory_order_relaxed;

std::optional<std::uint64_t> unlessNone(const std::uint64_t value, const std::uint64_t none) {
    return value != none ? std::optional(value) : std::nullopt;
}
} // namespace

DeedLog::DeedLog(const std::size_t most)
    : mMost(most)
    , mEntries(std::make_unique<Entry[]>(most)) {
    assert(most > 0);
}

DeedLog::~DeedLog() = default;

void DeedLog::add(const std::uint64_t thread, const Label role, const Deed& deed) {
    const std::uint64_t number = mNext.fetch_add(1, relaxed);
    Entry& entry = mEntries[number % mMost];
    std::uint64_t whole = entry.mWhole.load(relaxed);
    if (whole > number || !entry.mWhole.compare_exchange_strong(whole, sWriting, std::memory_order_acquire, relaxed)) {
        return;
    }
    std::atomic_thread_fence(std::memory_order_release);
    entry.mThread.store(thread, relaxed);
    entry.mRole.store(role, relaxed);
    entry.mDoing.store(deed.mDoing, relaxed);
    entry.mLabel.store(deed.mLabel, relaxed);
    entry.mBegan.store(deed.mBegan.time_since_epoch().count(), relaxed);
    entry.mTook.store(deed.mTook.count(), relaxed);
    entry.mBytes.store(deed.mBytes, relaxed);
    entry.mSubject.store(deed.mSubject.value_or(sNone), relaxed);
    entry.mAt.store(deed.mAt.value_or(sNone), relaxed);
    entry.mBy.store(deed.mBy.value_or(Label("")), relaxed);
    entry.mByInCalls.store(deed.mByInCalls.count(), relaxed);
    entry.mWhole.store(number + 1, std::memory_order_release);
}

void DeedLog::read(
    const std::chrono::steady_clock::time_point from,
    const std::chrono::steady_clock::time_point to,
    std::vector<LoggedDeed>& into
) const {
    into.clear();
    const std::uint64_t end = mNext.load(std::memory_order_acquire);
    for (std::uint64_t number = end - std::min<std::uint64_t>(end, mMost); number < end; ++number) {
        const Entry& entry = mEntries[number % mMost];
        if (entry.mWhole.load(std::memory_order_acquire) != number + 1) {
            continue;
        }
        const std::chrono::steady_clock::time_point began{ std::chrono::nanoseconds(entry.mBegan.load(relaxed)) };
        const std::chrono::nanoseconds took(entry.mTook.load(relaxed));
        if (began > to || began + took < from) {
            continue;
        }
        const Label by = entry.mBy.load(relaxed);
        const LoggedDeed logged{ .mThread = entry.mThread.load(relaxed),
            .mRole = entry.mRole.load(relaxed),
            .mDeed = { .mDoing = entry.mDoing.load(relaxed),
                .mLabel = entry.mLabel.load(relaxed),
                .mBegan = began,
                .mTook = took,
                .mBytes = entry.mBytes.load(relaxed),
                .mSubject = unlessNone(entry.mSubject.load(relaxed), sNone),
                .mAt = unlessNone(entry.mAt.load(relaxed), sNone),
                .mBy = by.getText().empty() ? std::nullopt : std::optional(by),
                .mByInCalls = std::chrono::nanoseconds(entry.mByInCalls.load(relaxed)) } };
        std::atomic_thread_fence(std::memory_order_acquire);
        if (entry.mWhole.load(relaxed) == number + 1) {
            into.push_back(logged);
        }
    }
}

std::uint64_t DeedLog::countLost() const {
    const std::uint64_t end = mNext.load(relaxed);
    return end - std::min<std::uint64_t>(end, mMost);
}
} // namespace Common
