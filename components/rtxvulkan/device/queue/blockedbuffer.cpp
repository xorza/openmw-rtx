#include "blockedbuffer.hpp"

#include <components/rtxvulkan/device/bringup/requirements.hpp>

namespace RtxVulkan {
BlockedBuffer::BlockedBuffer(
    const DeviceMakers makers,
    const std::uint32_t blockSize,
    const std::uint32_t stride,
    const VkBufferUsageFlags usage,
    const std::string_view name
)
    : mRun(makers, blockSize, stride, usage, name) {
    if constexpr (sDebugNames) {
        mTableName = std::string(name) + " blocks";
    }
}

void BlockedBuffer::reserve(Batch& batch, const std::uint32_t elements) {
    if (mRun.reserve(batch, elements) || !mTable.isWritten()) {
        mTable.write(batch, mRun.getAddresses(), mTableName);
    }
}
} // namespace RtxVulkan
