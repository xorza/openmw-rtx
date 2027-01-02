#pragma once

#include <chrono>
#include <cstdint>
#include <optional>

namespace Common {
/// What a thread had come to at one moment. Each only grows, so two of them say what lay between.
struct ThreadMoment {
    std::chrono::steady_clock::time_point mAt{};

    /// On a CPU.
    std::chrono::nanoseconds mRan{};

    /// Ready to run with no CPU free, where the system says.
    std::optional<std::chrono::nanoseconds> mReady = std::nullopt;

    /// Pages it touched that had to be fetched from a disk, where the system says.
    std::optional<std::uint64_t> mPagesFetched = std::nullopt;
};

/// What the system knows of one thread, which alone may ask (`Platform::clockOfThisThread`).
class ThreadClock {
public:
    ThreadClock() = default;
    virtual ~ThreadClock() = default;
    ThreadClock(const ThreadClock&) = delete;
    ThreadClock& operator=(const ThreadClock&) = delete;

    virtual ThreadMoment read() = 0;
};
} // namespace Common
