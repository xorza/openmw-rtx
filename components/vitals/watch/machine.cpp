#include "machine.hpp"

#include <array>
#include <chrono>
#include <optional>

#include <components/platform/power.hpp>
#include <components/platform/process.hpp>
#include <components/vitals/board.hpp>
#include <components/vitals/figure.hpp>
#include <components/vitals/limit.hpp>

namespace Vitals {
namespace {
/// It changes when somebody pulls a plug, and some firmware takes milliseconds to answer.
constexpr std::chrono::seconds sPowerPeriod{ 10 };
} // namespace

Machine::Stalls::Stalls(Board& board)
    : mMemory(board.addFigure("machine stalled for memory", Unit::Share, Kind::Total))
    , mStorage(board.addFigure("machine stalled for disk", Unit::Share, Kind::Total))
    , mCpu(board.addFigure("machine stalled for CPU", Unit::Share, Kind::Total))
    , mSwappedIn(board.addFigure("swapped in", Unit::Bytes, Kind::Total))
    , mSwappedOut(board.addFigure("swapped out", Unit::Bytes, Kind::Total)) {
    for (const Figure& figure : std::array{ mMemory, mStorage, mCpu }) {
        board.addLimit(
            {
                .mFigure = figure,
                .mSide = Limit::Side::Over,
                .mBound = 0.2,
                .mFor = std::chrono::seconds(3),
                .mFlag = &sMachineStalled,
            }
        );
    }
}

Machine::Machine(Board& board) {
    if (Platform::Process::machineStalls().has_value()) {
        mStalls.emplace(board);
    }
    const Platform::Power power = Platform::power();
    if (power.mOnBattery.has_value()) {
        mOnBattery = board.addFigure("on battery", Unit::Number, Kind::Level);
    }
    if (power.mHeldBack.has_value()) {
        mHeldBack = board.addFigure("held back to save power", Unit::Number, Kind::Level);
    }
}

void Machine::read(const std::chrono::steady_clock::time_point now) {
    if (mStalls.has_value()) {
        // A reading that failed leaves the last one standing.
        if (const std::optional<Platform::Process::MachineStalls> stalls = Platform::Process::machineStalls();
            stalls.has_value()) {
            using Seconds = std::chrono::duration<double>;
            mStalls->mMemory.set(Seconds(stalls->mMemorySome).count());
            mStalls->mStorage.set(Seconds(stalls->mStorageSome).count());
            mStalls->mCpu.set(Seconds(stalls->mCpuSome).count());
            mStalls->mSwappedIn.set(static_cast<double>(stalls->mSwappedInBytes));
            mStalls->mSwappedOut.set(static_cast<double>(stalls->mSwappedOutBytes));
        }
    }

    if (mPowerRead.has_value() && now - *mPowerRead < sPowerPeriod) {
        return;
    }
    mPowerRead = now;
    const Platform::Power power = Platform::power();
    if (mOnBattery.has_value() && power.mOnBattery.has_value()) {
        mOnBattery->set(*power.mOnBattery ? 1.0 : 0.0);
    }
    if (mHeldBack.has_value() && power.mHeldBack.has_value()) {
        mHeldBack->set(*power.mHeldBack ? 1.0 : 0.0);
    }
}
} // namespace Vitals
