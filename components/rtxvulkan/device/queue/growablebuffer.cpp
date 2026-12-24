#include "growablebuffer.hpp"

#include <algorithm>
#include <cassert>
#include <utility>
#include <variant>

#include <components/rtxvulkan/device/bringup/device.hpp>
#include <components/rtxvulkan/device/memory/barriers.hpp>
#include <components/rtxvulkan/device/memory/imageuse.hpp>

#include "batch.hpp"

namespace Rtx
{
    namespace
    {
        /// What a buffer holding `held` is made at for `needed`, which it does not hold.
        VkDeviceSize grownBy(const GrowableBuffer::Growth& growth, const VkDeviceSize held, const VkDeviceSize needed)
        {
            struct Rule
            {
                VkDeviceSize mHeld;
                VkDeviceSize mNeeded;

                VkDeviceSize operator()(GrowableBuffer::Doubling) const { return std::max(mNeeded, 2 * mHeld); }
                VkDeviceSize operator()(GrowableBuffer::Exact) const { return mNeeded; }
                VkDeviceSize operator()(const GrowableBuffer::Within within) const
                {
                    return grownWithin(mHeld, mNeeded, within.mRoom);
                }
            };
            return std::visit(Rule{ .mHeld = held, .mNeeded = needed }, growth);
        }
    }

    GrowableBuffer::GrowableBuffer(
        const Device& device, BufferKind kind, VkBufferUsageFlags usage, const char* name, const Growth growth)
        : mDevice(&device)
        , mKind(kind)
        , mUsage(usage)
        , mName(name)
        , mGrowth(growth)
        , mOwed(std::holds_alternative<Doubling>(growth)
                      && (kind == BufferKind::DeviceLocal || kind == BufferKind::HostWritten)
                  ? OwedGrowth(device.getMemory())
                  : OwedGrowth())
    {
    }

    bool GrowableBuffer::ensure(const VkDeviceSize bytes)
    {
        if (!mBuffer.isEmpty() && mBuffer.getSize() >= bytes)
            return false;

        mBuffer = Buffer::make(
            MemoryUse::Essential, *mDevice, mKind, grownBy(mGrowth, mBuffer.getSize(), bytes), mUsage, mName);
        // Its next growth makes it again at twice its size, beside this one until the frames reading it are done.
        mOwed.set(2 * mBuffer.getSize());
        return true;
    }

    void GrowableBuffer::letGo(Batch& batch)
    {
        if (mBuffer.isEmpty())
            return;
        batch.keep(std::move(mBuffer));
        mBuffer = Buffer();
        mOwed.set(0);
    }

    void GrowableBuffer::ensureKeeping(Batch& batch, const VkDeviceSize bytes)
    {
        assert((mUsage & VK_BUFFER_USAGE_TRANSFER_SRC_BIT) != 0 && (mUsage & VK_BUFFER_USAGE_TRANSFER_DST_BIT) != 0
            && "a table kept across a growth that cannot be copied");
        if (!mBuffer.isEmpty() && mBuffer.getSize() >= bytes)
            return;

        // Made beside the old, which the copy below reads: taken out first, so the growth buries nothing.
        const VkDeviceSize made = grownBy(mGrowth, mBuffer.getSize(), bytes);
        Buffer old = std::move(mBuffer);
        mBuffer = Buffer::make(MemoryUse::Essential, *mDevice, mKind, made, mUsage, mName);
        mOwed.set(2 * mBuffer.getSize());
        if (old.isEmpty())
            return;

        const VkCommandBuffer commands = batch.getCommands();
        old.copyTo(commands, mBuffer, old.getSize());
        handOver(commands, Use::sBufferCopyWrite, Use::sBufferCopyWrite);

        // Kept by the batch, which buries it under the submit that carries the copy: buried here,
        // at the record, it was stamped for whichever submit came next, which a batch deferred
        // past is not.
        batch.keep(std::move(old));
    }
}
