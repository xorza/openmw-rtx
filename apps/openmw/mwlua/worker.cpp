#include "worker.hpp"

#include <cstdint>

#include <apps/openmw/profile.hpp>
#include <components/debug/debuglog.hpp>
#include <components/settings/values.hpp>
#include <components/threads/threadsystem.hpp>

#include "luamanagerimp.hpp"

namespace MWLua {
namespace {
// Step size (roughly KBytes of GC work) per background-loop lua_gc call.
// Small enough that finishGc() never waits long for the step in flight.
constexpr std::int32_t sGcStepSize = 10;
} // namespace

Worker::Worker(Threads::ThreadSystem& threads, LuaManager& manager)
    : mManager(manager) {
    if (Settings::lua().mLuaNumThreads > 0) {
        mThread = threads.start("lua", Threads::Priority::Normal, [this] { run(); });
    }
}

Worker::~Worker() {
    if (mThread.isStarted()) {
        Log(
            Debug::Error
        ) << "Unexpected destruction of LuaWorker; likely there is an unhandled exception in the main thread.";
        join();
    }
}

void Worker::allowUpdate(
    Debug::FrameClock::time_point statsEpoch,
    std::uint32_t frameNumber,
    Debug::FrameStats& stats
) {
    if (!mThread.isStarted()) {
        return;
    }
    {
        std::scoped_lock lk(mMutex);
        mUpdateRequest = UpdateRequest{ .mStatsEpoch = statsEpoch,
            .mFrameNumber = frameNumber,
            .mStats = &stats,
            .mCollectsAfter = Settings::lua().mGcStepsPerFrame > 0 };
    }
    mCV.notifyOne();
}

void Worker::finishUpdate(
    Debug::FrameClock::time_point statsEpoch,
    std::uint32_t frameNumber,
    Debug::FrameStats& stats
) {
    if (mThread.isStarted()) {
        std::unique_lock lk(mMutex);
        mCV.wait(lk, [&] { return !mUpdateRequest.has_value(); });
        mGcRequest = false;
        mCV.wait(lk, [&] { return !mGcInProgress; });
    } else {
        update(statsEpoch, frameNumber, stats);
    }
}

void Worker::gc() {
    const std::int32_t steps = Settings::lua().mGcStepsPerFrame;
    if (steps <= 0) {
        return;
    }
    if (!mThread.isStarted()) {
        mManager.gcStep(steps);
        return;
    }
    {
        std::scoped_lock lk(mMutex);
        mGcRequest = true;
    }
    mCV.notifyOne();
}

void Worker::finishGc() {
    if (!mThread.isStarted()) {
        return;
    }
    std::unique_lock lk(mMutex);
    mGcRequest = false;
    mCV.wait(lk, [&] { return !mGcInProgress; });
}

void Worker::join() {
    if (mThread.isStarted()) {
        {
            std::scoped_lock lk(mMutex);
            mJoinRequest = true;
        }
        mCV.notifyOne();
        mThread = Threads::Thread();
    }
}

void Worker::update(Debug::FrameClock::time_point statsEpoch, std::uint32_t frameNumber, Debug::FrameStats& stats) {
    OMW::ScopedProfile<OMW::UserStatsType::Lua> profile(statsEpoch, frameNumber, stats);

    mManager.update();
}

void Worker::run() noexcept {
    while (true) {
        std::unique_lock lk(mMutex);
        mCV.wait(lk, [&] { return mUpdateRequest.has_value() || mGcRequest || mJoinRequest; });
        if (mJoinRequest) {
            break;
        }

        if (!mUpdateRequest.has_value()) {
            // GC step with the lock dropped: finishGc() can post its stop request
            // while the step runs. The mutex guards only the flags.
            mGcInProgress = true;
            lk.unlock();
            bool isDone = false;
            try {
                isDone = mManager.gcStep(sGcStepSize);
            } catch (const std::exception& e) {
                Log(Debug::Error) << "Failed to run Lua GC step: " << e.what();
                isDone = true;
            }
            lk.lock();
            mGcInProgress = false;
            if (isDone) {
                mGcRequest = false;
            }
            if (!mGcRequest) {
                lk.unlock();
                mCV.notifyOne();
            }
            continue;
        }

        try {
            update(mUpdateRequest->mStatsEpoch, mUpdateRequest->mFrameNumber, *mUpdateRequest->mStats);
        } catch (const std::exception& e) {
            Log(Debug::Error) << "Failed to update LuaManager: " << e.what();
        }

        // The state is this thread's until `finishUpdate`, and the main thread draws meanwhile.
        mGcRequest = mUpdateRequest->mCollectsAfter;
        mUpdateRequest.reset();
        lk.unlock();
        mCV.notifyOne();
    }
}
} // namespace MWLua
