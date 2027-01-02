#pragma once

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <optional>

#include "deed.hpp"

namespace Common {
/// **The states a thread was in over a stretch of time, which together are the whole of it**: it ran, it was ready and
/// no CPU was free, it stood in a wait or a call with a name, or it stood still and nothing says why.
struct FrameShare {
    std::chrono::nanoseconds mTook{};
    std::chrono::nanoseconds mRan{};

    /// Where the system says. Where it does not, this time is among the unnamed.
    std::optional<std::chrono::nanoseconds> mReady = std::nullopt;

    /// Stood in what was noted, less what it ran or was ready within.
    std::chrono::nanoseconds mNamed{};

    /// Pages fetched from a disk, where the system says: a name for part of the unnamed.
    std::optional<std::uint64_t> mPagesFetched = std::nullopt;

    /// The longest wait that lay in no other.
    std::optional<Deed> mLongestWait = std::nullopt;

    /// What is left: the driver's own locks, the heap's, a page from a disk.
    std::chrono::nanoseconds unnamed() const {
        // The system counts a thread's states by other clocks than the wall's, so their sum may pass it a little.
        return std::max(
            mTook - mRan - mReady.value_or(std::chrono::nanoseconds::zero()) - mNamed, std::chrono::nanoseconds::zero()
        );
    }
};
} // namespace Common
