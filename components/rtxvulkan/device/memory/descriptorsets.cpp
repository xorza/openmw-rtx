#include "descriptorsets.hpp"

#include <algorithm>

#include <components/rtxvulkan/device/bringup/logicaldevice.hpp>

namespace RtxVulkan {
DescriptorSets::DescriptorSets(
    Graveyard& graveyard,
    const std::span<const VkDescriptorSetLayoutBinding> bindings,
    const VkDescriptorSetLayout layout,
    const std::uint32_t count,
    const VkDescriptorPoolCreateFlags flags
) {
    // One size per descriptor type the bindings use, summed over the bindings and the sets:
    // what the layout declares is what the pool has to hold, and nothing else.
    std::vector<VkDescriptorPoolSize> sizes;
    for (const VkDescriptorSetLayoutBinding& binding : bindings) {
        const auto same = [&](const VkDescriptorPoolSize& size) { return size.type == binding.descriptorType; };
        const auto found = std::ranges::find_if(sizes, same);
        if (found != sizes.end()) {
            found->descriptorCount += binding.descriptorCount * count;
        } else {
            sizes.push_back(
                VkDescriptorPoolSize{
                    .type = binding.descriptorType, .descriptorCount = binding.descriptorCount * count }
            );
        }
    }

    const VkDescriptorPoolCreateInfo describePool{
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
        .pNext = nullptr,
        .flags = flags,
        .maxSets = count,
        .poolSizeCount = static_cast<std::uint32_t>(sizes.size()),
        .pPoolSizes = sizes.data(),
    };
    mPool = Owned<VkDescriptorPool, vkDestroyDescriptorPool>::make(
        graveyard, vkCreateDescriptorPool, describePool, "vkCreateDescriptorPool"
    );

    const std::vector<VkDescriptorSetLayout> layouts(count, layout);
    const VkDescriptorSetAllocateInfo allocate{
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
        .pNext = nullptr,
        .descriptorPool = mPool.get(),
        .descriptorSetCount = count,
        .pSetLayouts = layouts.data(),
    };
    mSets.resize(count);
    checkVk(
        graveyard.getDevice(), vkAllocateDescriptorSets(graveyard.getDevice().getHandle(), &allocate, mSets.data()),
        "vkAllocateDescriptorSets"
    );
}

void updateSets(const LogicalDevice& device, const std::span<const VkWriteDescriptorSet> writes) {
    if (writes.empty()) {
        return;
    }

    vkUpdateDescriptorSets(device.getHandle(), static_cast<std::uint32_t>(writes.size()), writes.data(), 0, nullptr);
}
} // namespace RtxVulkan
