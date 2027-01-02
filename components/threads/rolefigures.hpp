#pragma once

#include <chrono>
#include <cstdint>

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

    /// How long those that ended ran on a CPU.
    std::chrono::nanoseconds mRan{};

    /// What they did, which stands as long as the `ThreadSystem`.
    const Common::RoleTallies* mTallies = nullptr;
};
} // namespace Threads
