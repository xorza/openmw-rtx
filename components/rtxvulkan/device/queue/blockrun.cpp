#include "blockrun.hpp"

#include <string>
#include <utility>

#include <components/rtx/common/align.hpp>
#include <components/rtxvulkan/device/bringup/device.hpp>
#include <components/rtxvulkan/device/bringup/requirements.hpp>
#include <components/rtxvulkan/device/memory/barriers.hpp>
#include <components/rtxvulkan/device/memory/imageuse.hpp>
#include <components/rtxvulkan/device/memory/memory.hpp>

#include "batch.hpp"
#include "uploads.hpp"

namespace Rtx
{
    BlockRun::BlockRun(const Device& device, const std::uint32_t blockSize, const std::uint32_t stride,
        const VkBufferUsageFlags usage, const std::string_view name)
        : mDevice(&device)
        // A shader reaches a block through a pointer out of the table, and a buffer only has an
        // address if it was created saying so. `TRANSFER_DST` because a block is filled and written
        // by the device rather than by the host: `writeAt` says why.
        , mUsage(usage | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT)
        , mBlockSize(blockSize)
        , mStride(stride)
        , mOwed(device.getMemory())
    {
        assert(blockSize > 0 && stride > 0);
        mOwed.set(getBlockBytes());

        // Kept only where a capture could read them: a release build names nothing, and building
        // them is a trip to the heap apiece.
        if constexpr (sDebugNames)
            mName = name;
    }

    bool BlockRun::reserve(Batch& batch, std::uint32_t elements)
    {
        // **A first block only once a run lands**: a stream no mesh of the scene carries, the second texture
        // coordinates of every picture's scene, holds no block, which no shader reads where no run names it.
        const auto wanted = static_cast<std::uint32_t>(alignUp(elements, mBlockSize) / mBlockSize);
        if (wanted <= mBlocks.size())
            return false;

        while (mBlocks.size() < wanted)
        {
            std::string name;
            if constexpr (sDebugNames)
                name = mName + " " + std::to_string(mBlocks.size());

            Buffer made = Buffer::deviceLocal(*mDevice, getBlockBytes(), mUsage, name);

            // Zeroed at birth, not left as the allocator found it: a block is longer than what is put in
            // it and holds gaps between the runs handed out, which a picture must not depend on.
            made.clear(batch.getCommands());

            mAddresses.push_back(made.getDeviceAddress());
            mBlocks.push_back(std::move(made));
        }

        // The fills above and the copies after them write the same bytes: a run written into a block this
        // call just emptied is a write after a write, which the queue orders on its own for neither. Found
        // by the layers.
        handOver(batch.getCommands(), Use::sBufferClearWrite,
            BufferUse{ VK_PIPELINE_STAGE_2_COPY_BIT | VK_PIPELINE_STAGE_2_CLEAR_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT });
        return true;
    }

    void BlockRun::writeInto(Uploads& uploads, std::uint32_t element, std::span<const std::byte> bytes)
    {
        assert(blockOf(element) < mBlocks.size());

        uploads.write(mBlocks[blockOf(element)], offsetOf(element), bytes);
    }
}
