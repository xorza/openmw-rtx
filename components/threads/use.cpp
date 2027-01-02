#include "use.hpp"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <format>
#include <functional>
#include <iterator>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <components/common/time/clock.hpp>
#include <components/common/vitals/deed.hpp>
#include <components/common/vitals/label.hpp>
#include <components/common/vitals/roletallies.hpp>
#include <components/common/vitals/timespread.hpp>
#include <components/platform/thread.hpp>

#include "rolefigures.hpp"
#include "threadsystem.hpp"

namespace Threads {
namespace {
using std::chrono::nanoseconds;

constexpr std::chrono::milliseconds sWorthSaying{ 1 };

/// `name` without the number that tells it from the others of its kind.
std::string_view kindOf(std::string_view name) {
    const std::size_t last = name.find_last_not_of("0123456789");
    if (last != std::string_view::npos && last + 1 < name.size()) {
        name = name.substr(0, last + 1);
        name = name.substr(0, name.find_last_not_of(" -_:#") + 1);
    }
    return name;
}

/// Every kind, its living threads' time and its dead ones' together.
std::vector<KindUse> readKinds(const ThreadSystem& threads) {
    std::vector<RoleFigures> roles;
    threads.read(roles);
    std::vector<KindUse> kinds;
    kinds.reserve(roles.size());
    for (const RoleFigures& role : roles) {
        kinds.push_back(
            { .mName = std::string(role.mRole.getText()),
                .mIsOurs = true,
                .mAlive = role.mAlive,
                .mStarted = role.mStarted,
                .mRan = role.mRan,
                .mReady = role.mReady }
        );
    }

    for (const Platform::ThreadUse& thread : Platform::threadsOfThisProcess()) {
        const std::string_view name = thread.mIsFirst ? std::string_view("main") : kindOf(thread.mName);
        // The system keeps a name's first letters alone.
        auto kind = std::ranges::find_if(kinds, [&](const KindUse& known) {
            return known.mName == name
                || (known.mIsOurs && name.size() == Platform::sThreadNameLength && known.mName.starts_with(name));
        });
        if (kind == kinds.end()) {
            kind = kinds.insert(kind, KindUse{ .mName = std::string(name) });
        }
        if (!kind->mIsOurs || thread.mIsFirst) {
            ++kind->mAlive;
        }
        kind->mRan += thread.mRan;
        if (thread.mReady.has_value()) {
            kind->mReady = kind->mReady.value_or(nanoseconds::zero()) + *thread.mReady;
        }
    }
    return kinds;
}

/// What `now` has over `before`. A thread that ended between the two halves of a reading may be in neither.
KindUse growthOf(KindUse now, const KindUse& before) {
    now.mStarted -= before.mStarted;
    now.mRan = std::max(now.mRan - before.mRan, nanoseconds::zero());
    if (now.mReady.has_value()) {
        now.mReady = std::max(*now.mReady - before.mReady.value_or(nanoseconds::zero()), nanoseconds::zero());
    }
    return now;
}

DeedUse growthOf(const Common::Tallied& now, const Common::Tally& before) {
    Common::TimeSpread spread = now.mTally.mSpread;
    for (std::size_t step = 0; step < Common::TimeSpread::sSteps; ++step) {
        spread.mCounts[step] -= before.mSpread.mCounts[step];
    }
    return { .mDoing = now.mDoing,
        .mLabel = now.mLabel,
        .mCount = now.mTally.mCount - before.mCount,
        .mBytes = now.mTally.mBytes - before.mBytes,
        .mSum = now.mTally.mSum - before.mSum,
        .mMedian = spread.atShare(0.5, now.mTally.mLongest),
        .mP99 = spread.atShare(0.99, now.mTally.mLongest),
        .mLongest = spread.atShare(1.0, now.mTally.mLongest) };
}

/// The rows of `doing` that took long enough to be worth saying, the longest in all first and `most` of them.
std::vector<const DeedUse*> longestOf(
    const std::vector<DeedUse>& deeds,
    const Common::Doing doing,
    const std::size_t most
) {
    std::vector<const DeedUse*> found;
    for (const DeedUse& deed : deeds) {
        if (deed.mDoing == doing && deed.mSum >= sWorthSaying) {
            found.push_back(&deed);
        }
    }
    std::ranges::stable_sort(found, std::ranges::greater{}, &DeedUse::mSum);
    found.resize(std::min(most, found.size()));
    return found;
}

const DeedUse* find(const std::vector<DeedUse>& deeds, const Common::Doing doing, const Common::Label label) {
    const auto found = std::ranges::find_if(deeds, [&](const DeedUse& deed) {
        return deed.mDoing == doing && deed.mLabel == label;
    });
    return found == deeds.end() ? nullptr : &*found;
}

/// Adds `line` under `heading` where it says anything.
void addLine(std::string& text, const std::string_view heading, const std::string_view line) {
    if (!line.empty()) {
        std::format_to(std::back_inserter(text), "{}{}: {}", text.empty() ? "" : "\n", heading, line);
    }
}

std::string_view comma(const std::string& line) {
    return line.empty() ? "" : "; ";
}
} // namespace

ThreadsUse UseReader::take() {
    std::vector<KindUse> kinds = readKinds(mThreads);
    std::vector<RoleFigures> roles;
    mThreads.read(roles);
    std::vector<Common::Tallied> tallied;
    for (const RoleFigures& role : roles) {
        role.mTallies->read(tallied);
    }

    ThreadsUse use;
    for (const KindUse& now : kinds) {
        const auto before = std::ranges::find(mKinds, now.mName, &KindUse::mName);
        use.mKinds.push_back(growthOf(now, before != mKinds.end() ? *before : KindUse{}));
    }
    for (const Common::Tallied& now : tallied) {
        const auto before = std::ranges::find_if(mTallied, [&](const Common::Tallied& row) {
            return row.mDoing == now.mDoing && row.mLabel == now.mLabel;
        });
        const DeedUse grown = growthOf(now, before != mTallied.end() ? before->mTally : Common::Tally{});
        if (grown.mCount > 0) {
            use.mDeeds.push_back(grown);
        }
    }
    mKinds = std::move(kinds);
    mTallied = std::move(tallied);
    return use;
}

std::string ThreadsUse::describe(const std::size_t most) const {
    using Common::millisecondsOf;
    std::string text;

    std::string locks;
    for (const DeedUse* const lock : longestOf(mDeeds, Common::Doing::Lock, most)) {
        std::format_to(
            std::back_inserter(locks), "{}\"{}\" {} times for {:.1f} ms, {:.1f} at the longest", comma(locks),
            lock->mLabel.getText(), lock->mCount, millisecondsOf(lock->mSum), millisecondsOf(lock->mLongest)
        );
        const DeedUse* const behind = find(mDeeds, Common::Doing::BehindCall, lock->mLabel);
        if (behind != nullptr && behind->mSum >= sWorthSaying) {
            std::format_to(std::back_inserter(locks), ", {:.1f} of it behind a file", millisecondsOf(behind->mSum));
        }
    }
    addLine(text, "Waited longest for the locks", locks);

    std::string queues;
    for (const DeedUse* const queue : longestOf(mDeeds, Common::Doing::Queued, most)) {
        std::format_to(
            std::back_inserter(queues),
            "{}\"{}\" {} pieces, {:.1f} ms at the median, {:.1f} p99, {:.1f} at the longest", comma(queues),
            queue->mLabel.getText(), queue->mCount, millisecondsOf(queue->mMedian), millisecondsOf(queue->mP99),
            millisecondsOf(queue->mLongest)
        );
    }
    for (const DeedUse& full : mDeeds) {
        if (full.mDoing == Common::Doing::Full) {
            std::format_to(
                std::back_inserter(queues), "{}\"{}\" full {} times", comma(queues), full.mLabel.getText(), full.mCount
            );
        }
    }
    addLine(text, "Work lay in the queues", queues);

    std::string calls;
    for (const DeedUse* const call : longestOf(mDeeds, Common::Doing::Call, most)) {
        std::format_to(
            std::back_inserter(calls),
            "{}\"{}\" {} times for {:.1f} ms, {:.3f} at the median, {:.1f} p99, {:.1f} at "
            "the longest",
            comma(calls), call->mLabel.getText(), call->mCount, millisecondsOf(call->mSum),
            millisecondsOf(call->mMedian), millisecondsOf(call->mP99), millisecondsOf(call->mLongest)
        );
    }
    addLine(text, "Stood in calls", calls);

    std::string batches;
    for (const DeedUse* const batch : longestOf(mDeeds, Common::Doing::Batch, most)) {
        const DeedUse* const turns = find(mDeeds, Common::Doing::Turn, batch->mLabel);
        if (turns != nullptr) {
            std::format_to(
                std::back_inserter(batches), "{}\"{}\" {:.0f}% of its hands' {:.1f} ms, its longest piece {:.1f}",
                comma(batches), batch->mLabel.getText(),
                100.0 * millisecondsOf(turns->mSum) / millisecondsOf(batch->mSum), millisecondsOf(batch->mSum),
                millisecondsOf(turns->mLongest)
            );
        }
    }
    addLine(text, "Batches worked", batches);

    std::vector<const KindUse*> busiest;
    for (const KindUse& kind : mKinds) {
        if (kind.mRan >= sWorthSaying) {
            busiest.push_back(&kind);
        }
    }
    std::ranges::stable_sort(busiest, std::ranges::greater{}, &KindUse::mRan);
    busiest.resize(std::min(most, busiest.size()));
    std::string threads;
    for (const KindUse* const kind : busiest) {
        std::format_to(
            std::back_inserter(threads), "{}\"{}\" {:.1f} ms", comma(threads), kind->mName, millisecondsOf(kind->mRan)
        );
        if (kind->mReady.has_value() && *kind->mReady >= sWorthSaying) {
            std::format_to(
                std::back_inserter(threads), " and {:.1f} ready with no CPU free", millisecondsOf(*kind->mReady)
            );
        }
    }
    addLine(text, "Threads ran", threads);
    return text;
}
} // namespace Threads
