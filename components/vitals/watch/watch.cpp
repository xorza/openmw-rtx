#include "watch.hpp"

#include <chrono>
#include <stop_token>

#include <components/debug/debuglog.hpp>
#include <components/platform/thread.hpp>
#include <components/threads/thread.hpp>
#include <components/threads/threadsystem.hpp>
#include <components/vitals/board.hpp>
#include <components/vitals/flag.hpp>
#include <components/vitals/telling.hpp>

namespace Vitals {
namespace {
constexpr std::chrono::seconds sPeriod{ 1 };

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

Watch::Watch(Threads::ThreadSystem& threads, Board& board, const Speaks speaks)
    : mBoard(board)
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
    look();
    mTeller.finish(mTold);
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
