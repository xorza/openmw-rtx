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
        mUpdateRequest = UpdateRequest{ .mStatsEpoch = statsEpoch, .mFrameNumber = frameNumber, .mStats = &stats };
    }
    mCV.notify_one();
}

void Worker::finishUpdate(
    Debug::FrameClock::time_point statsEpoch,
    std::uint32_t frameNumber,
    Debug::FrameStats& stats
) {
    if (mThread.isStarted()) {
        std::unique_lock<std::mutex> lk(mMutex);
        mCV.wait(lk, [&] { return !mUpdateRequest.has_value(); });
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
    mCV.notify_one();
}

void Worker::finishGc() {
    if (!mThread.isStarted()) {
        return;
    }
    std::unique_lock<std::mutex> lk(mMutex);
    mGcRequest = false;
    mCV.wait(lk, [&] { return !mGcInProgress; });
}

void Worker::join() {
    if (mThread.isStarted()) {
        {
            std::scoped_lock lk(mMutex);
            mJoinRequest = true;
        }
        mCV.notify_one();
        mThread = Threads::Thread();
    }
}

void Worker::update(Debug::FrameClock::time_point statsEpoch, std::uint32_t frameNumber, Debug::FrameStats& stats) {
    OMW::ScopedProfile<OMW::UserStatsType::Lua> profile(statsEpoch, frameNumber, stats);

    mManager.update();
}

void Worker::run() noexcept {
    while (true) {
        std::unique_lock<std::mutex> lk(mMutex);
        mCV.wait(lk, [&] { return mUpdateRequest.has_value() || mGcRequest || mJoinRequest; });
        if (mJoinRequest) {
            break;
        }

        if (!mUpdateRequest.has_value()) {
            // GC step with the lock dropped: finishGc() can post its stop request
            // while the step runs. The mutex guards only the flags.
            mGcInProgress = true;
            lk.unlock();
            bool cycleFinished = false;
            try {
                cycleFinished = mManager.gcStep(sGcStepSize);
            } catch (const std::exception& e) {
                Log(Debug::Error) << "Failed to run Lua GC step: " << e.what();
                cycleFinished = true;
            }
            lk.lock();
            mGcInProgress = false;
            if (cycleFinished) {
                mGcRequest = false;
            }
            if (!mGcRequest) {
                lk.unlock();
                mCV.notify_one();
            }
            continue;
        }

        try {
            update(mUpdateRequest->mStatsEpoch, mUpdateRequest->mFrameNumber, *mUpdateRequest->mStats);
        } catch (const std::exception& e) {
            Log(Debug::Error) << "Failed to update LuaManager: " << e.what();
        }

        mUpdateRequest.reset();
        lk.unlock();
        mCV.notify_one();
    }
}
} // namespace MWLua
