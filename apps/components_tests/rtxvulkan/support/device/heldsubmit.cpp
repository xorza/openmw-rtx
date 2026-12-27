#include "heldsubmit.hpp"

#include <chrono>
#include <cstdint>
#include <span>
#include <thread>
#include <utility>

#include <volk.h>

#include <components/platform/thread.hpp>
#include <components/rtxvulkan/device/bringup/result.hpp>
#include <components/rtxvulkan/device/lifetime/timeline.hpp>
#include <components/rtxvulkan/device/queue/commands.hpp>

namespace Rtx::Testing
{
    HeldSubmit::HeldSubmit(const Device& device)
        : mDevice(device)
        , mGate(makeTimelineSemaphore(device, "test hold"))
    {
    }

    HeldSubmit::~HeldSubmit()
    {
        // Joined first, so what the opener released is known here.
        mOpener = std::jthread();

        if (!mReleased)
            release();
    }

    std::uint64_t HeldSubmit::submit(Recording&& recording)
    {
        const VkSemaphoreSubmitInfo wait{
            .sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO,
            .pNext = nullptr,
            .semaphore = mGate.get(),
            .value = 1,
            .stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
            .deviceIndex = 0,
        };
        return std::move(recording).submit(std::span(&wait, 1));
    }

    void HeldSubmit::releaseAfter(const std::chrono::milliseconds delay)
    {
        mOpener = Platform::startThread("held submit", [this, delay] {
            std::this_thread::sleep_for(delay);
            release();
        });
    }

    void HeldSubmit::release()
    {
        mReleased = true;

        const VkSemaphoreSignalInfo signal{
            .sType = VK_STRUCTURE_TYPE_SEMAPHORE_SIGNAL_INFO,
            .pNext = nullptr,
            .semaphore = mGate.get(),
            .value = 1,
        };
        checkVk(mDevice, vkSignalSemaphore(mDevice.getHandle(), &signal), "vkSignalSemaphore");
    }
}
