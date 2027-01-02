#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include <components/common/vitals/deed.hpp>
#include <components/common/vitals/label.hpp>
#include <components/common/vitals/roletallies.hpp>

namespace Threads {
class ThreadSystem;

/// What the threads of one name came to over a stretch of time.
struct KindUse {
    std::string mName;

    /// Whether the `ThreadSystem` started them: a library's thread is known by what the system says of it alone.
    bool mIsOurs = false;
    std::uint32_t mAlive = 0;
    std::uint32_t mStarted = 0;

    /// On a CPU, and ready with none free, where the system says.
    std::chrono::nanoseconds mRan{};
    std::optional<std::chrono::nanoseconds> mReady = std::nullopt;
};

/// What one thing that threads do, under one name, came to over a stretch of time. Its shares and its longest are the
/// ends of `Common::TimeSpread`'s steps, 6.25% high at the most.
struct DeedUse {
    Common::Doing mDoing = Common::Doing::Lock;
    Common::Label mLabel{ "" };
    std::uint64_t mCount = 0;
    std::uint64_t mBytes = 0;
    std::chrono::nanoseconds mSum{};
    std::chrono::nanoseconds mMedian{};
    std::chrono::nanoseconds mP99{};
    std::chrono::nanoseconds mLongest{};
};

struct ThreadsUse {
    std::vector<KindUse> mKinds;
    std::vector<DeedUse> mDeeds;

    /// How long the locks were waited for, how long work lay in its queues, what share of a batch's hands worked, and
    /// what the threads ran: a line each, of the `most` that matter, and no line where nothing of it does.
    std::string describe(std::size_t most) const;
};

/// **Reads what the threads did since it last did**, every thread of the process among them. One a reader of the
/// figures, as each keeps what it read last.
class UseReader {
public:
    explicit UseReader(const ThreadSystem& threads)
        : mThreads(threads) {}

    ThreadsUse take();

private:
    const ThreadSystem& mThreads;
    std::vector<KindUse> mKinds;
    std::vector<Common::Tallied> mTallied;
};
} // namespace Threads
