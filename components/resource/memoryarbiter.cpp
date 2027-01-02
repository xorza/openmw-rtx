#include "memoryarbiter.hpp"

#include <algorithm>
#include <chrono>
#include <mutex>
#include <utility>

#include <components/platform/process.hpp>
#include <components/vitals/board.hpp>
#include <components/vitals/limit.hpp>

#include "cachebudget.hpp"

namespace Resource {
MemoryArbiter::Figures::Figures(Vitals::Board& board)
    : mAvailable(board.addFigure("memory available", Vitals::Unit::Bytes, Vitals::Kind::Level))
    , mGame(board.addFigure("this game", Vitals::Unit::Bytes, Vitals::Kind::Level))
    , mHeapFree(board.addFigure("heap free", Vitals::Unit::Bytes, Vitals::Kind::Level))
    , mCaches(board.addFigure("caches", Vitals::Unit::Bytes, Vitals::Kind::Level))
    , mBudget(board.addFigure("caches' budget", Vitals::Unit::Bytes, Vitals::Kind::Level))
    , mReloaded(board.addFigure("cache entries loaded again", Vitals::Unit::Number, Vitals::Kind::Total)) {
    using Side = Vitals::Limit::Side;
    constexpr double gibibyte = 1024.0 * 1024.0 * 1024.0;
    board.addLimit(
        { .mFigure = mAvailable,
            .mSide = Side::Under,
            .mBound = gibibyte,
            .mFor = std::chrono::seconds(5),
            .mFlag = &sMemoryLow }
    );
    board.addLimit(
        { .mFigure = mAvailable,
            .mSide = Side::Under,
            .mBound = gibibyte / 4.0,
            .mFor = std::chrono::seconds(2),
            .mFlag = &sMemoryOut }
    );
    board.addLimit(
        { .mFigure = mReloaded,
            .mSide = Side::Over,
            .mBound = 50.0,
            .mFor = std::chrono::seconds(3),
            .mFlag = &sCacheThrash }
    );
}

MemoryArbiter::MemoryArbiter(Vitals::Board& board, CacheBudget& budget, SystemSampler::Sources sources)
    : mBudget(budget)
    , mFigures(board)
    , mSampler(std::move(sources)) {}

void MemoryArbiter::tick(const std::chrono::steady_clock::time_point now) {
    mBudget.destroyEvicted();
    const CacheFlows flows = mBudget.takeFlows();
    const std::chrono::steady_clock::time_point began = std::chrono::steady_clock::now();
    const SystemReading reading = mSampler.sample(now, flows);
    const std::chrono::nanoseconds took = std::chrono::steady_clock::now() - began;
    {
        const std::scoped_lock lock(mMutex);
        mSlowestRead = std::max(mSlowestRead, took);
    }
    take(reading);

    if (const std::optional<Platform::Process::MemoryHeld> held = Platform::Process::memoryHeld(); held.has_value()) {
        mFigures.mGame.set(static_cast<double>(held->anonymousBytes()));
    }
    mFigures.mCaches.set(static_cast<double>(mBudget.getHeld()));
    mFigures.mReloaded.set(static_cast<double>(mBudget.getReloaded()));
}

void MemoryArbiter::postDeviceHeld(const std::optional<std::uint64_t> held) {
    const std::scoped_lock lock(mMutex);
    mDeviceHeld = held;
}

std::optional<std::uint64_t> MemoryArbiter::getDeviceBound() const {
    const std::scoped_lock lock(mMutex);
    return mShare.getBound();
}

std::optional<std::uint64_t> MemoryArbiter::getAvailable() const {
    const std::scoped_lock lock(mMutex);
    return mAvailable;
}

std::chrono::nanoseconds MemoryArbiter::takeSlowestRead() {
    const std::scoped_lock lock(mMutex);
    return std::exchange(mSlowestRead, std::chrono::nanoseconds{});
}

void MemoryArbiter::take(const SystemReading& reading) {
    std::uint64_t claim = 0;
    {
        const std::scoped_lock lock(mMutex);
        // The share follows its readings over time, so it reads on every tick, the device's arrivals or none: a
        // claim that only arrivals read stood withheld from the caches for good once they stopped.
        if (mDeviceHeld.has_value() && reading.mAvailable.has_value()) {
            mShare.read(*mDeviceHeld, *reading.mAvailable, reading.mAt - mLastAt.value_or(reading.mAt));
        }
        claim = mShare.getClaim();
        mAvailable = reading.mAvailable;
        mLastAt = reading.mAt;
    }
    mBudget.yieldTo(claim);
    mBudget.setBytes(CacheBudget::derive(reading.mAvailable, mBudget.getHeld(), reading.mHeapFree));

    mFigures.mHeapFree.set(static_cast<double>(reading.mHeapFree));
    if (reading.mAvailable.has_value()) {
        mFigures.mAvailable.set(static_cast<double>(*reading.mAvailable));
        mFigures.mBudget.set(static_cast<double>(mBudget.getBytes()));
    }
}
} // namespace Resource
