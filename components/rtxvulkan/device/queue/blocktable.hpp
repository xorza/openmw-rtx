#pragma once

#include <span>
#include <string_view>

#include <vulkan/vulkan_core.h>

#include <components/rtxvulkan/device/memory/buffer.hpp>

namespace Rtx
{
    class Batch;

    /// **The table of block addresses a shader resolves a global id through**: its address is what the frame block
    /// carries, and a shader divides an id by the block's size to find its row here. Written by whoever owns the
    /// blocks, one run's (`BlockedBuffer`) or two kinds joined (`JoinedBlocks`).
    class BlockTable
    {
    public:
        /// Makes the table again of `addresses`, or of one null address where there is none, so every table a frame
        /// names is a buffer.
        void write(Batch& batch, std::span<const VkDeviceAddress> addresses, std::string_view name);

        bool isWritten() const { return !mTable.isEmpty(); }

        /// Names the table for the next submit, as `Buffer::addressFor` does.
        VkDeviceAddress getAddress() const { return mTable.addressFor(); }

        VkDeviceSize getBytes() const { return mTable.getSize(); }

    private:
        Buffer mTable;
    };
}
