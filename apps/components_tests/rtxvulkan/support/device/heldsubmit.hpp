#pragma once

#include <chrono>
#include <cstdint>
#include <thread>

#include <volk.h>

#include <components/rtxvulkan/device/bringup/device.hpp>
#include <components/rtxvulkan/device/bringup/handles.hpp>
#include <components/rtxvulkan/device/bringup/owned.hpp>
#include <components/rtxvulkan/device/queue/commands.hpp>

namespace Rtx::Testing
{
    /// A submit the queue cannot start until the host says so: it waits on a timeline semaphore of its own that only
    /// `release` signals.
    ///
    /// **What makes "a submit still on the queue" a state a test can stand in.** A copy or a dispatch is finished
    /// before the host has asked whether it is, so a test of what a host write must wait for would otherwise race a
    /// device that always wins.
    class HeldSubmit
    {
    public:
        explicit HeldSubmit(const Device& device);

        /// Lets the queue start it on the way out, so a test that fails behind the hold does not
        /// leave the pool's teardown waiting for a submit that can never run.
        ~HeldSubmit();

        HeldSubmit(const HeldSubmit&) = delete;
        HeldSubmit& operator=(const HeldSubmit&) = delete;

        /// Submits `recording` behind the hold, with whatever the pool has deferred ahead of it.
        /// Returns the value the submit signals on the timeline.
        std::uint64_t submit(Recording&& recording);

        void release();

        /// Lets it start `delay` from now, from a thread of its own, so a test can stand inside a
        /// wait while the hold opens under it. A wait that returns sooner did not wait, which is
        /// what a bound of `delay` on it says; the thread is joined with the hold.
        ///
        /// **A delay and not a latch the test counts down ahead of its wait**: nothing says a thread has entered
        /// the device's wait, so a hold opened on a signal opens at once, and a call that never waited would then
        /// return to a submit that has run, as one that waited does. The time is what tells the two apart.
        void releaseAfter(std::chrono::milliseconds delay);

    private:
        const Device& mDevice;
        Immediate<VkSemaphore, vkDestroySemaphore> mGate;
        std::jthread mOpener;
        bool mReleased = false;
    };
}
