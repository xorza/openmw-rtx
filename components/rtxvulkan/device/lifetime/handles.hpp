#pragma once

#include <cstdint>
#include <span>
#include <string_view>
#include <utility>

#include <volk.h>

#include <components/rtx/image/texturewrap.hpp>
#include <components/rtxvulkan/device/bringup/bindingtable.hpp>

#include "owned.hpp"

namespace Rtx
{
    class Device;

    /// The handles this renderer makes in one place and holds in many, each as its `Owned`: the
    /// type already says what it owns and when it ends, so what is left to say is how one is made.
    using Sampler = Owned<VkSampler, vkDestroySampler>;
    using Semaphore = Owned<VkSemaphore, vkDestroySemaphore>;
    using Fence = Owned<VkFence, vkDestroyFence>;
    using QueryPool = Owned<VkQueryPool, vkDestroyQueryPool>;

    /// A binary semaphore, for what a present hands back and forth: the timeline is the queue's
    /// one clock and a swapchain cannot read it.
    Semaphore makeSemaphore(const Device& device);

    /// A descriptor set layout and the bindings it was made from, so whatever writes a set of it
    /// reads each binding's type and count from the one statement of them.
    class SetLayout
    {
    public:
        SetLayout(Owned<VkDescriptorSetLayout, vkDestroyDescriptorSetLayout>&& handle,
            std::span<const VkDescriptorSetLayoutBinding> bindings)
            : mHandle(std::move(handle))
            , mBindings(bindings)
        {
        }

        VkDescriptorSetLayout get() const { return mHandle.get(); }
        const BindingTable& getBindings() const { return mBindings; }

    private:
        Owned<VkDescriptorSetLayout, vkDestroyDescriptorSetLayout> mHandle;
        BindingTable mBindings;
    };

    /// A descriptor set layout, for `GBuffer::describeLayout` and its siblings to build theirs
    /// through. `flags` is what a push descriptor set needs; `next` is binding flags for a bindless
    /// set, read here and never kept.
    SetLayout makeSetLayout(const Device& device, std::span<const VkDescriptorSetLayoutBinding> bindings,
        VkDescriptorSetLayoutCreateFlags flags = 0, const void* next = nullptr);

    /// The two shapes this renderer reads images through, both linear over the whole chain, because
    /// written out per class the fields drift. Targets clamp to the edge, since a bloom level or a
    /// volume slice runs to the edge of what it was given; content addresses its edges as the file said
    /// — repeating for what tiles, nearly everything, and clamping along whichever axis a banner's or a
    /// flame's sheet stops at.
    Sampler makeTargetSampler(const Device& device, std::string_view name);
    Sampler makeContentSampler(const Device& device, std::string_view name, TextureWrap wrap = TextureWrap::Repeat);

    /// Content as `makeContentSampler` reads it, filtered anisotropically by up to `anisotropy`, or
    /// the most the device takes where that is less: for a read that states its footprint
    /// (`textureGrad`), and for no read that names a level, which the filtering moves. One or less
    /// filters isotropically, at the level of the footprint's long axis.
    Sampler makeFootprintSampler(
        const Device& device, std::string_view name, TextureWrap wrap, std::uint32_t anisotropy);

    /// Linear over the whole chain and nothing past the edge: a field that ends in still water
    /// reads as still water beyond it.
    Sampler makeBorderSampler(const Device& device, std::string_view name);
}
