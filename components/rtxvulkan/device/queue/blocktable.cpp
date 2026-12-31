#include "blocktable.hpp"

#include <array>

#include "batch.hpp"

namespace RtxVulkan {
void BlockTable::write(Batch& batch, const std::span<const VkDeviceAddress> addresses, const std::string_view name) {
    // Made again rather than written in place, which is what a table of a few dozen addresses is worth: the
    // address changes, and every frame carries it afresh. Addressable and never bound, because the frame block is
    // how a shader reaches it. Uploaded through the batch into video memory and ordered ahead of what reads it. A
    // frame in flight carries the old one's address and reads it on every hit, which its burial covers.
    constexpr std::array<VkDeviceAddress, 1> sNone{};
    mTable = uploadBuffer(
        batch, addresses.empty() ? std::span<const VkDeviceAddress>(sNone) : addresses,
        VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT, name
    );
}
} // namespace RtxVulkan
