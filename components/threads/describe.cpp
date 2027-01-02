#include "describe.hpp"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <format>
#include <string>
#include <vector>

#include <components/common/time/clock.hpp>
#include <components/common/vitals/deed.hpp>
#include <components/common/vitals/label.hpp>
#include <components/common/vitals/roletallies.hpp>

#include "rolefigures.hpp"
#include "threadsystem.hpp"

namespace Threads {
namespace {
constexpr std::chrono::milliseconds sWorthSaying{ 1 };

struct Waited {
    Common::Label mLock;
    std::uint64_t mCount = 0;
    std::chrono::nanoseconds mSum{};
    std::chrono::nanoseconds mLongest{};
    std::chrono::nanoseconds mBehindCalls{};
};
} // namespace

std::string describeLocks(const ThreadSystem& threads, const std::size_t most) {
    std::vector<RoleFigures> roles;
    threads.read(roles);

    std::vector<Common::Tallied> rows;
    for (const RoleFigures& role : roles) {
        role.mTallies->read(rows);
    }

    std::vector<Waited> locks;
    for (const Common::Tallied& row : rows) {
        if (row.mDoing != Common::Doing::Lock && row.mDoing != Common::Doing::BehindCall) {
            continue;
        }
        auto lock = std::ranges::find(locks, row.mLabel, &Waited::mLock);
        if (lock == locks.end()) {
            lock = locks.insert(lock, Waited{ .mLock = row.mLabel });
        }
        if (row.mDoing == Common::Doing::BehindCall) {
            lock->mBehindCalls += row.mTally.mSum;
            continue;
        }
        lock->mCount += row.mTally.mCount;
        lock->mSum += row.mTally.mSum;
        lock->mLongest = std::max(lock->mLongest, row.mTally.mLongest);
    }
    std::erase_if(locks, [](const Waited& lock) { return lock.mSum < sWorthSaying; });
    std::ranges::stable_sort(locks, std::ranges::greater{}, &Waited::mSum);
    locks.erase(locks.begin() + static_cast<std::ptrdiff_t>(std::min(most, locks.size())), locks.end());

    std::string text;
    for (const Waited& lock : locks) {
        text += std::format(
            "{}\"{}\" {} times for {:.1f} ms, {:.1f} at the longest", text.empty() ? "" : "; ", lock.mLock.getText(),
            lock.mCount, Common::millisecondsOf(lock.mSum), Common::millisecondsOf(lock.mLongest)
        );
        if (lock.mBehindCalls > std::chrono::nanoseconds::zero()) {
            text += std::format(", {:.1f} of it behind a file", Common::millisecondsOf(lock.mBehindCalls));
        }
    }
    return text;
}
} // namespace Threads
