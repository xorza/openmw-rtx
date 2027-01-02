#pragma once

#include <chrono>
#include <cstdint>
#include <optional>

#include <components/common/vitals/label.hpp>

namespace Common {
class RoleTallies;
}

namespace Threads {
/// One kind of thread: every one that was started under one name.
struct RoleFigures {
    Common::Label mRole;
    std::uint32_t mAlive = 0;
    std::uint32_t mStarted = 0;

    /// How long those that ended ran on a CPU, and stood ready with none free, where the system says: of those alive
    /// `Platform::threadsOfThisProcess` says it.
    std::chrono::nanoseconds mRan{};
    std::optional<std::chrono::nanoseconds> mReady = std::nullopt;

    /// What they did, which stands as long as the `ThreadSystem`.
    const Common::RoleTallies* mTallies = nullptr;
};
} // namespace Threads
