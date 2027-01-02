#include "useflags.hpp"

#include <chrono>
#include <cstdint>
#include <format>

#include <components/common/time/clock.hpp>
#include <components/common/vitals/deed.hpp>
#include <components/disk/use.hpp>
#include <components/threads/use.hpp>
#include <components/vitals/board.hpp>

namespace Vitals {
namespace {
/// An eighth of a frame at 120 Hz. A longest wait is known to 6.25%.
constexpr std::chrono::milliseconds sWaitMost{ 1 };

constexpr std::uint64_t sOpensMost = 16;
} // namespace

void raiseUse(Board& board, const Threads::ThreadsUse& threads, const Disk::DiskUse& disk) {
    for (const Threads::DeedUse& deed : threads.mDeeds) {
        const bool isIdle = deed.mDoing == Common::Doing::BehindIdle;
        if ((isIdle || deed.mDoing == Common::Doing::BehindCall) && deed.mLongest > sWaitMost) {
            board.raise(
                isIdle ? sBehindIdle : sBehindDisk,
                { .mSubject = deed.mLabel.getText(),
                    .mNote
                    = std::format("{} times for {:.1f} ms in all", deed.mCount, Common::millisecondsOf(deed.mSum)),
                    .mWorst = Common::millisecondsOf(deed.mLongest) }
            );
        }
    }
    for (const Disk::FileUse& file : disk.mOpenedAgain) {
        if (file.mFigures.mOpens > sOpensMost) {
            board.raise(
                sOpenedAgain,
                { .mSubject = file.mName, .mNote = "", .mWorst = static_cast<double>(file.mFigures.mOpens) }
            );
        }
    }
}
} // namespace Vitals
