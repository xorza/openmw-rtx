#include "graveyard.hpp"

#include <cassert>
#include <limits>

#include <components/rtxvulkan/device/bringup/logicaldevice.hpp>

#include "timeline.hpp"

namespace Rtx
{
    Graveyard::Graveyard(const LogicalDevice& device, const Timeline& timeline)
        : mDevice(device)
        , mTimeline(timeline)
    {
    }

    // An exception here ends the process, which is what this function means.
    // NOLINTNEXTLINE(bugprone-exception-escape)
    Graveyard::~Graveyard()
    {
        // What the queue's own idle left: burials stamped for a submit nobody will make now, and
        // what the parts declared after this one buried as the device came apart.
        collectIdle();
    }

    void Graveyard::bury(const EndHandle end, const std::uint64_t handle)
    {
        if (handle == 0)
            return;

        // The stamp is read under the lock, so the queue holds its burials in stamp order whatever
        // thread made them.
        const std::scoped_lock lock(mLock);
        mHeld.hold(mTimeline.getNext(), BuriedHandle{ .mEnd = end, .mHandle = handle });
    }

    void Graveyard::collect()
    {
        freeThrough(mTimeline.getKnownFinished());
    }

    void Graveyard::collectIdle()
    {
        assert(mTimeline.isIdle() && "every handle held destroyed under a submit still on the queue");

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

        mHeld.releaseThrough(
            finished, [&](const BuriedHandle& buried) { buried.mEnd(mDevice.getHandle(), buried.mHandle); });
    }
}
