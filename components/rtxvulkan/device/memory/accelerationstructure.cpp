#include "accelerationstructure.hpp"

#include <components/rtxvulkan/device/bringup/logicaldevice.hpp>

#include "buffer.hpp"

namespace Rtx
{
    AccelerationStructure::AccelerationStructure(Graveyard& graveyard, const VkAccelerationStructureTypeKHR type,
        const VkBuffer buffer, const VkDeviceSize offset, const VkDeviceSize size)
    {
        const VkAccelerationStructureCreateInfoKHR create{
            .sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_CREATE_INFO_KHR,
            .pNext = nullptr,
            .createFlags = 0,
            .buffer = buffer,
            .offset = offset,
            .size = size,
            .type = type,
            .deviceAddress = 0,
        };
        mHandle = Owned<VkAccelerationStructureKHR, vkDestroyAccelerationStructureKHR>::make(
            graveyard, vkCreateAccelerationStructureKHR, create, "vkCreateAccelerationStructureKHR");

        // Asked before anything is built into it: an address belongs to the structure from the
        // moment it is created, and what a barrier orders is the contents arriving.
        const VkAccelerationStructureDeviceAddressInfoKHR address{
            .sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_DEVICE_ADDRESS_INFO_KHR,
            .pNext = nullptr,
            .accelerationStructure = mHandle.get(),
        };
        mAddress = vkGetAccelerationStructureDeviceAddressKHR(graveyard.getDevice().getHandle(), &address);
    }

    AccelerationStructure AccelerationStructure::bottomLevel(
        Graveyard& graveyard, const VkBuffer buffer, const VkDeviceSize offset, const VkDeviceSize size)
    {
        return AccelerationStructure(graveyard, VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR, buffer, offset, size);
    }

    AccelerationStructure AccelerationStructure::topLevel(
        Graveyard& graveyard, const Buffer& storage, const VkDeviceSize size, const std::string_view name)
    {
        AccelerationStructure made(
            graveyard, VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR, storage.getHandle(), 0, size);
        graveyard.getDevice().setName(made.mHandle.get(), name);
        return made;
    }
}
