#include "graveyard.hpp"

#include <cassert>
#include <cstdint>
#include <limits>
#include <mutex>
#include <utility>

#include <components/rtxvulkan/device/bringup/device.hpp>
#include <components/rtxvulkan/device/bringup/timeline.hpp>

namespace Rtx
{
    void buryHandle(const Device& device, const EndHandle end, const std::uint64_t handle)
    {
        device.getGraveyard().bury(end, handle);
    }

    void buryMemory(const Device& device, DeviceMemory&& memory)
    {
        device.getGraveyard().bury(std::move(memory));
    }

    Graveyard::Graveyard(const Device& device)
        : mDevice(device)
    {
    }

    // An exception here ends the process, which is what this function means.
    // NOLINTNEXTLINE(bugprone-exception-escape)
    Graveyard::~Graveyard()
    {
        // What the device's own idle left: burials stamped for a submit nobody will make now, and
        // what the members declared after this one buried as the device came apart.
        collectIdle();
    }

    void Graveyard::bury(const EndHandle end, const std::uint64_t handle)
    {
        // The stamp is read under the lock, so the queue holds its burials in stamp order whatever
        // thread made them.
        if (handle == 0)
            return;
        const std::scoped_lock lock(mLock);
        mHeld.hold(mDevice.getTimeline().getNext(), Burial(BuriedHandle{ .mEnd = end, .mHandle = handle }));
    }

    void Graveyard::bury(DeviceMemory&& memory)
    {
        const std::scoped_lock lock(mLock);
        mHeld.hold(mDevice.getTimeline().getNext(), Burial(std::move(memory)));
    }

    void Graveyard::collect()
    {
        freeThrough(mDevice.getTimeline().getKnownFinished());
    }

    void Graveyard::collectIdle()
    {
        assert(mDevice.getTimeline().isIdle() && "everything held destroyed under a submit still on the queue");

        freeThrough(std::numeric_limits<std::uint64_t>::max());
    }

    std::size_t Graveyard::getHeldCount() const
    {
        const std::scoped_lock lock(mLock);
        return mHeld.size();
    }

    void Graveyard::freeThrough(const std::uint64_t finished)
    {
        const std::scoped_lock lock(mLock);

        mHeld.releaseThrough(finished, [&](Burial& burial) {
            if (auto* const buried = std::get_if<BuriedHandle>(&burial))
                buried->mEnd(mDevice, buried->mHandle);
            else
                std::get<DeviceMemory>(burial).releaseNow();
        });
    }
}
