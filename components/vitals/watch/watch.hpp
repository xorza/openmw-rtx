#pragma once

#include <vector>

#include <components/threads/thread.hpp>

#include "machine.hpp"
#include "teller.hpp"

namespace Threads {
class ThreadSystem;
}

namespace Vitals {
class Board;

/// **Once a second: reads the machine, samples the board and writes the log**, on a thread of its own, so that a hang
/// is recorded too. What it does at its end says how the session went.
class Watch {
public:
    Watch(Threads::ThreadSystem& threads, Board& board, Speaks speaks);
    ~Watch();

    Watch(const Watch&) = delete;
    Watch& operator=(const Watch&) = delete;

private:
    void look();
    void write();

    const Threads::ThreadSystem& mThreads;
    Board& mBoard;
    Machine mMachine;
    Teller mTeller;
    std::vector<Telling> mTold;

    /// The last member: it looks at every one above.
    Threads::Thread mThread;
};
} // namespace Vitals
