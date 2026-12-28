#include "pipelinelayout.hpp"

#include <algorithm>
#include <array>
#include <cassert>
#include <cstddef>
#include <cstdint>

#include <components/rtxvulkan/device/device.hpp>
#include <components/rtxvulkan/shaders/shared/counts.h>

namespace Rtx
{
    namespace
    {
        /// `bindings`, and the census after them where `counted`: past every binding a pass numbers.
        BindingTable withCensus(std::span<const VkDescriptorSetLayoutBinding> bindings, const bool counted)
        {
            std::array<VkDescriptorSetLayoutBinding, BindingTable::sMost> all{};
            std::copy(bindings.begin(), bindings.end(), all.begin());
            std::size_t count = bindings.size();
            if (counted)
            {
                assert(count < BindingTable::sMost && "a pass with no room left for the census");
                assert((bindings.empty() || bindings.back().binding < Shaders::BIND_CENSUS)
                    && "a pass binding past the census");
                all[count++] = VkDescriptorSetLayoutBinding{ .binding = Shaders::BIND_CENSUS,
                    .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
                    .descriptorCount = 1,
                    .stageFlags = VK_SHADER_STAGE_ALL,
                    .pImmutableSamplers = nullptr };
            }
            return BindingTable(std::span(all.data(), count));
        }
    }

    PipelineLayout::PipelineLayout(const Device& device, std::span<const VkDescriptorSetLayoutBinding> bindings,
        const VkPushConstantRange& push, const SharedSetLayouts& shared)
        : mOwn(bindings)
        , mCensus(device.getCensus())
        , mSetLayout(makeSetLayout(device.getGraveyard(), withCensus(bindings, mCensus != nullptr).get(),
              VK_DESCRIPTOR_SET_LAYOUT_CREATE_PUSH_DESCRIPTOR_BIT))
        , mPush(push)
    {
        assert(push.offset == 0 && "a push range that does not start at nought");

        std::array<VkDescriptorSetLayout, Shaders::SET_COUNT> sets{};
        const std::array<const SetLayout*, Shaders::SET_COUNT> named = shared.byNumber();
        for (std::uint32_t set = 0; set < Shaders::SET_COUNT; ++set)
            if (named[set] != nullptr)
            {
                sets[set] = named[set]->get();
                mShared[set] = named[set]->getBindings();
            }
        sets[Shaders::SET_PASS] = mSetLayout.get();

        for (std::uint32_t set = 0; set < Shaders::SET_COUNT; ++set)
            if (sets[set] != VK_NULL_HANDLE)
                mSetCount = set + 1;

        for (std::uint32_t set = 0; set < mSetCount; ++set)
            assert(
                sets[set] != VK_NULL_HANDLE && "a shared set below one the pipeline reads, with no layout to name it");

        const bool pushes = push.size > 0;
        const VkPipelineLayoutCreateInfo pipelineLayout{
            .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
            .pNext = nullptr,
            .flags = 0,
            .setLayoutCount = mSetCount,
            .pSetLayouts = sets.data(),
            .pushConstantRangeCount = pushes ? 1u : 0u,
            .pPushConstantRanges = pushes ? &push : nullptr,
        };
        mHandle = Owned<VkPipelineLayout, vkDestroyPipelineLayout>::make(
            device.getGraveyard(), vkCreatePipelineLayout, pipelineLayout, "vkCreatePipelineLayout");
    }

    SetTables PipelineLayout::getSetTables() const
    {
        SetTables tables{};
        for (std::uint32_t set = 0; set < Shaders::SET_COUNT; ++set)
            if (mShared[set].has_value())
                tables[set] = &*mShared[set];
        tables[Shaders::SET_PASS] = &mOwn;
        return tables;
    }
}
