#include "handles.hpp"

#include <algorithm>
#include <cstdint>

#include <components/rtxvulkan/device/bringup/logicaldevice.hpp>
#include <components/rtxvulkan/device/bringup/physicaldevice.hpp>

namespace Rtx
{
    Semaphore makeSemaphore(Graveyard& graveyard)
    {
        const VkSemaphoreCreateInfo create{
            .sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO, .pNext = nullptr, .flags = 0
        };
        return Semaphore::make(graveyard, vkCreateSemaphore, create, "vkCreateSemaphore");
    }

    SetLayout makeSetLayout(Graveyard& graveyard, std::span<const VkDescriptorSetLayoutBinding> bindings,
        VkDescriptorSetLayoutCreateFlags flags, const void* next)
    {
        const VkDescriptorSetLayoutCreateInfo describe{
            .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
            .pNext = next,
            .flags = flags,
            .bindingCount = static_cast<std::uint32_t>(bindings.size()),
            .pBindings = bindings.data(),
        };
        return SetLayout(Owned<VkDescriptorSetLayout, vkDestroyDescriptorSetLayout>::make(
                             graveyard, vkCreateDescriptorSetLayout, describe, "vkCreateDescriptorSetLayout"),
            bindings);
    }

    namespace
    {
        Sampler createSampler(Graveyard& graveyard, const VkSamplerCreateInfo& describe, std::string_view name)
        {
            Sampler handle = Sampler::make(graveyard, vkCreateSampler, describe, "vkCreateSampler");
            graveyard.getDevice().setName(handle.get(), name);
            return handle;
        }

        /// Linear within a level, over the whole chain, and comparing nothing: what every sampler here
        /// shares, with the levels blended as `mipmaps` says and each axis addressed as its mode says.
        VkSamplerCreateInfo describeLinear(const VkSamplerMipmapMode mipmaps, const VkSamplerAddressMode u,
            const VkSamplerAddressMode v, const VkSamplerAddressMode w)
        {
            return VkSamplerCreateInfo{
                .sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO,
                .pNext = nullptr,
                .flags = 0,
                .magFilter = VK_FILTER_LINEAR,
                .minFilter = VK_FILTER_LINEAR,
                .mipmapMode = mipmaps,
                .addressModeU = u,
                .addressModeV = v,
                .addressModeW = w,
                .mipLodBias = 0.0f,
                // Off, and not an oversight: every fetch through a content sampler names its own
                // level, and the device moves an explicit level under anisotropic filtering —
                // `makeFootprintSampler` turns it on for the reads that state a footprint instead.
                .anisotropyEnable = VK_FALSE,
                .maxAnisotropy = 0.0f,
                .compareEnable = VK_FALSE,
                .compareOp = VK_COMPARE_OP_NEVER,
                .minLod = 0.0f,
                .maxLod = VK_LOD_CLAMP_NONE,
                .borderColor = VK_BORDER_COLOR_FLOAT_TRANSPARENT_BLACK,
                .unnormalizedCoordinates = VK_FALSE,
            };
        }

        /// Addressed as the file said: `makeContentSampler`'s shape.
        VkSamplerCreateInfo describeContent(const TextureWrap wrap)
        {
            return describeLinear(VK_SAMPLER_MIPMAP_MODE_LINEAR,
                clampsS(wrap) ? VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE : VK_SAMPLER_ADDRESS_MODE_REPEAT,
                clampsT(wrap) ? VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE : VK_SAMPLER_ADDRESS_MODE_REPEAT,
                VK_SAMPLER_ADDRESS_MODE_REPEAT);
        }
    }

    Sampler makeTargetSampler(Graveyard& graveyard, std::string_view name)
    {
        return createSampler(graveyard,
            describeLinear(VK_SAMPLER_MIPMAP_MODE_NEAREST, VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
                VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE, VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE),
            name);
    }

    Sampler makeContentSampler(Graveyard& graveyard, std::string_view name, const TextureWrap wrap)
    {
        return createSampler(graveyard, describeContent(wrap), name);
    }

    Sampler makeFootprintSampler(
        Graveyard& graveyard, std::string_view name, const TextureWrap wrap, const std::uint32_t anisotropy)
    {
        const float most = graveyard.getDevice()
                               .getPhysicalDevice()
                               .getProperties()
                               .mProperties2.properties.limits.maxSamplerAnisotropy;

        VkSamplerCreateInfo describe = describeContent(wrap);
        describe.anisotropyEnable = anisotropy > 1 ? VK_TRUE : VK_FALSE;
        describe.maxAnisotropy = std::min(static_cast<float>(anisotropy), most);

        return createSampler(graveyard, describe, name);
    }

    Sampler makeBorderSampler(Graveyard& graveyard, std::string_view name)
    {
        return createSampler(graveyard,
            describeLinear(VK_SAMPLER_MIPMAP_MODE_LINEAR, VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER,
                VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER, VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER),
            name);
    }
}
