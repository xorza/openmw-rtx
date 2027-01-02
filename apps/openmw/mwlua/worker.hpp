#pragma once

#include <cstdint>
#include <optional>

#include <components/common/locking/condition.hpp>
#include <components/common/locking/mutex.hpp>
#include <components/debug/framestats.hpp>
#include <components/threads/thread.hpp>

namespace Threads {
class ThreadSystem;
}

namespace MWLua {
class LuaManager;

class Worker {
public:
    Worker(Threads::ThreadSystem& threads, LuaManager& manager);

    ~Worker();

    void allowUpdate(Debug::FrameClock::time_point statsEpoch, std::uint32_t frameNumber, Debug::FrameStats& stats);

    // Waits for the update, and stops the garbage collection that follows it.
    void finishUpdate(Debug::FrameClock::time_point statsEpoch, std::uint32_t frameNumber, Debug::FrameStats& stats);

    // Starts incremental garbage collection on the Lua thread. Runs in small
    // steps until finishGc() is called or there is no more to collect.
    // Without a Lua thread, does the configured amount of GC synchronously
    // instead.
    void gc();

    // Stops garbage collection, waiting only for the step in flight. Must be
    // called before the main thread touches the Lua state again.
    void finishGc();

    void join();

private:
    struct UpdateRequest {
        Debug::FrameClock::time_point mStatsEpoch;
        std::uint32_t mFrameNumber;
        Debug::FrameStats* mStats;
        bool mCollectsAfter;
    };

    void update(Debug::FrameClock::time_point statsEpoch, std::uint32_t frameNumber, Debug::FrameStats& stats);

    void run() noexcept;

    LuaManager& mManager;
    Mutex mMutex{ "lua worker" };
    Condition mCV;
    std::optional<UpdateRequest> mUpdateRequest;
    bool mGcRequest = false;
    bool mGcInProgress = false;
    bool mJoinRequest = false;

    /// Not started where the settings ask for no Lua thread.
    Threads::Thread mThread;
};
} // namespace MWLua
