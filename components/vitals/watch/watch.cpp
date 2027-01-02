#include "watch.hpp"

#include <array>
#include <chrono>
#include <cstddef>
#include <stop_token>
#include <string>
#include <utility>

#include <components/debug/debuglog.hpp>
#include <components/disk/filesystem.hpp>
#include <components/disk/use.hpp>
#include <components/platform/thread.hpp>
#include <components/threads/thread.hpp>
#include <components/threads/threadsystem.hpp>
#include <components/threads/use.hpp>
#include <components/vitals/board.hpp>
#include <components/vitals/flag.hpp>
#include <components/vitals/telling.hpp>

#include "useflags.hpp"

namespace Vitals {
namespace {
constexpr std::chrono::seconds sPeriod{ 1 };

/// How many rows of each kind the session's last lines name.
constexpr std::size_t sRowsSaid = 10;

Debug::Level levelOf(const Weight weight) {
    switch (weight) {
        case Weight::Fault:
            return Debug::Error;
        case Weight::Cost:
            return Debug::Warning;
        case Weight::Sign:
            break;
    }
    return Debug::Info;
}
} // namespace

Watch::Watch(Threads::ThreadSystem& threads, const Disk::FileSystem& disk, Board& board, const Speaks speaks)
    : mUse(threads)
    , mDiskUse(disk)
    , mBoard(board)
    , mMachine(board)
    , mTeller(board, speaks)
    , mThread(threads.start("vitals", Threads::Priority::Normal, [this](const std::stop_token& stop) {
        look();
        while (Platform::sleepUnlessStopped(stop, sPeriod)) {
            look();
        }
    })) {}

Watch::~Watch() {
    mThread = Threads::Thread();
    const Threads::ThreadsUse threads = mUse.take();
    const Disk::DiskUse disk = mDiskUse.take();
    raiseUse(mBoard, threads, disk);
    look();
    mTeller.finish(mTold);
    for (std::string& lines : std::array{ threads.describe(sRowsSaid), disk.describe(sRowsSaid) }) {
        if (!lines.empty()) {
            mTold.push_back({ .mWeight = Weight::Sign, .mText = std::move(lines) });
        }
    }
    write();
}

void Watch::look() {
    const std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now();
    mMachine.read(now);
    mBoard.sample(now);
    mTeller.tell(now, mTold);
    write();
}

void Watch::write() {
    const TellingScope telling;
    for (const Telling& told : mTold) {
        Log(levelOf(told.mWeight)) << told.mText;
    }
    mTold.clear();
}
} // namespace Vitals
