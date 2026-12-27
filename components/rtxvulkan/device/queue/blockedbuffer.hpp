#pragma once

#include <cstdint>
#include <span>
#include <string>
#include <string_view>

#include <vulkan/vulkan_core.h>

#include <components/rtxvulkan/device/memory/devicemakers.hpp>

#include "blockrun.hpp"
#include "blocktable.hpp"

namespace Rtx
{
    class Batch;
    class Uploads;

    /// **A run of blocks and the table of their addresses**, written again where the run made a block and once
    /// before that.
    class BlockedBuffer
    {
    public:
        /// `BlockRun`'s.
        BlockedBuffer(DeviceMakers makers, std::uint32_t blockSize, std::uint32_t stride, VkBufferUsageFlags usage,
            std::string_view name);

        /// `BlockRun::reserve`, and the table written again where it made a block.
        void reserve(Batch& batch, std::uint32_t elements);

        /// `BlockRun::writeAt`.
        template <class T>
        void writeAt(Uploads& uploads, std::uint32_t at, std::span<const T> values)
        {
            mRun.writeAt(uploads, at, values);
        }

        /// The blocks, for what reads an element's address or a block itself.
        const BlockRun& getRun() const { return mRun; }

        /// `BlockTable::getAddress`.
        VkDeviceAddress getTableAddress() const { return mTable.getAddress(); }

        VkDeviceSize getBytes() const { return mRun.getBytes(); }

    private:
        BlockRun mRun;

        /// What the table is called, or nothing where no build names any.
        std::string mTableName;
        BlockTable mTable;
    };
}
