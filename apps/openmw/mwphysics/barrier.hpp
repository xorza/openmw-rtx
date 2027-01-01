#pragma once

#include <cstdint>
#include <mutex>

#include <components/common/locking/condition.hpp>
#include <components/common/locking/mutex.hpp>

namespace MWPhysics {
/// @brief Synchronize several threads
class Barrier {
public:
    /// @param count number of threads to wait on
    explicit Barrier(std::uint32_t count)
        : mThreadCount(count) {}

    /// @brief stop execution of threads until count distinct threads reach this
    /// point
    /// @param func callable to be executed once after all threads have met
    template <class Callback>
    void wait(Callback&& func) {
        std::unique_lock lock(mMutex);

        ++mRendezvousCount;
        const std::uint32_t currentGeneration = mGeneration;
        if (mRendezvousCount == mThreadCount || mThreadCount == 0) {
            ++mGeneration;
            mRendezvousCount = 0;
            func();
            mRendezvous.notifyAll();
        } else {
            mRendezvous.wait(lock, [&]() { return mGeneration != currentGeneration; });
        }
    }

private:
    std::uint32_t mThreadCount;
    std::uint32_t mRendezvousCount = 0;
    std::uint32_t mGeneration = 0;
    mutable Mutex mMutex{ "physics barrier" };
    Condition mRendezvous;
};
} // namespace MWPhysics
