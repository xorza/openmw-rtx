#include "roletallies.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <memory>
#include <mutex>
#include <vector>

#include "deed.hpp"
#include "label.hpp"
#include "timespread.hpp"

namespace Common {
namespace {
constexpr std::size_t sDoings = static_cast<std::size_t>(Doing::BehindCall) + 1;
} // namespace

RoleTallies::RoleTallies()
    : mRows(std::make_unique<Row[]>(sRowsMost + sDoings)) {
    for (std::size_t at = 0; at < sDoings; ++at) {
        mRows[sRowsMost + at].mDoing = static_cast<Doing>(at);
    }
}

RoleTallies::~RoleTallies() = default;

RoleTallies::Row& RoleTallies::rowOf(const Doing doing, const Label label) {
    const char* const name = label.getText().data();
    const auto find = [&](const std::size_t used) -> Row* {
        for (std::size_t at = 0; at < used; ++at) {
            if (mRows[at].mName == name && mRows[at].mDoing == doing) {
                return &mRows[at];
            }
        }
        return nullptr;
    };
    if (Row* const row = find(mUsed.load(std::memory_order_acquire))) {
        return *row;
    }

    const std::scoped_lock lock(mGrows);
    const std::size_t used = mUsed.load(std::memory_order_relaxed);
    if (Row* const row = find(used)) {
        return *row;
    }
    if (used == sRowsMost) {
        return mRows[sRowsMost + static_cast<std::size_t>(doing)];
    }
    Row& row = mRows[used];
    row.mName = name;
    row.mDoing = doing;
    row.mLabel = label;
    mUsed.store(used + 1, std::memory_order_release);
    return row;
}

void RoleTallies::add(const Deed& deed) {
    Row& row = rowOf(deed.mDoing, deed.mLabel);
    row.mCount.fetch_add(1, std::memory_order_relaxed);
    row.mBytes.fetch_add(deed.mBytes, std::memory_order_relaxed);
    row.mSum.fetch_add(deed.mTook.count(), std::memory_order_relaxed);
    row.mSpread[TimeSpread::stepOf(deed.mTook)].fetch_add(1, std::memory_order_relaxed);

    std::int64_t longest = row.mLongest.load(std::memory_order_relaxed);
    while (deed.mTook.count() > longest
        && !row.mLongest.compare_exchange_weak(longest, deed.mTook.count(), std::memory_order_relaxed)) {
    }
}

void RoleTallies::read(std::vector<Tallied>& into) const {
    const std::size_t began = into.size();
    const auto take = [&](const Row& row) {
        const std::uint64_t count = row.mCount.load(std::memory_order_relaxed);
        if (count == 0) {
            return;
        }
        auto held
            = std::find_if(into.begin() + static_cast<std::ptrdiff_t>(began), into.end(), [&](const Tallied& other) {
                  return other.mDoing == row.mDoing && other.mLabel == row.mLabel;
              });
        if (held == into.end()) {
            held = into.insert(held, Tallied{ .mDoing = row.mDoing, .mLabel = row.mLabel, .mTally = {} });
        }
        Tally& tally = held->mTally;
        tally.mCount += count;
        tally.mBytes += row.mBytes.load(std::memory_order_relaxed);
        tally.mSum += std::chrono::nanoseconds(row.mSum.load(std::memory_order_relaxed));
        tally.mLongest
            = std::max(tally.mLongest, std::chrono::nanoseconds(row.mLongest.load(std::memory_order_relaxed)));
        for (std::size_t step = 0; step < TimeSpread::sSteps; ++step) {
            tally.mSpread.mCounts[step] += row.mSpread[step].load(std::memory_order_relaxed);
        }
    };

    const std::size_t used = mUsed.load(std::memory_order_acquire);
    for (std::size_t at = 0; at < used; ++at) {
        take(mRows[at]);
    }
    for (std::size_t at = 0; at < sDoings; ++at) {
        take(mRows[sRowsMost + at]);
    }
}
} // namespace Common
