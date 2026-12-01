#include "splitblendpass.hpp"

#include <array>
#include <cassert>
#include <cstdint>

#include <components/rtx/renderer/channel.hpp>
#include <components/rtx/shaders/gbuffer.h>
#include <components/rtxvulkan/device/memory/buffer.hpp>
#include <components/rtxvulkan/device/memory/image.hpp>
#include <components/rtxvulkan/frame/gbuffer.hpp>
#include <components/rtxvulkan/pipeline/dispatch.hpp>

namespace Rtx
{
    namespace
    {
        constexpr std::array<VkDescriptorSetLayoutBinding, Shaders::SPLIT_BLEND_BINDINGS> sBindings{
            computeBinding(Shaders::SPLIT_BLEND_BIND_LIGHT, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE),
            computeBinding(Shaders::SPLIT_BLEND_BIND_COMPOSED, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE),
            computeBinding(Shaders::SPLIT_BLEND_BIND_MOTION, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE),
            computeBinding(Shaders::SPLIT_BLEND_BIND_STAGE_RECORD, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE),
            computeBinding(Shaders::SPLIT_BLEND_BIND_UPSCALE_MASKS, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE),
            computeBinding(Shaders::SPLIT_BLEND_BIND_TILES, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER),
        };

        ComputePipeline<Shaders::SplitBlendConstants> makeBlend(
            const Device& device, const PipelineLayout& layout, const UpscaleMasks masks)
        {
            std::array<std::uint32_t, Shaders::SPLIT_BLEND_SPEC_COUNT> specialization{};
            specialization[Shaders::SPLIT_BLEND_SPEC_UPSCALE_MASKS]
                = masks == UpscaleMasks::Written ? VK_TRUE : VK_FALSE;
            return ComputePipeline<Shaders::SplitBlendConstants>(device,
                { .mLayout = layout,
                    .mModule = "splitblend.comp.spv",
                    .mName = "split blend",
                    .mSpecialization = specialization });
        }
    }

    SplitBlendPass::SplitBlendPass(const Device& device, const UpscaleMasks masks)
        : mLayout(computeLayout<Shaders::SplitBlendConstants>(device, sBindings))
        , mPipeline(makeBlend(device, mLayout, masks))
    {
    }

    void SplitBlendPass::record(const VkCommandBuffer commands, const GBuffer& buffer, const Images& images,
        const Shaders::SplitBlendConstants& constants) const
    {
        assert(buffer.getWidth() >= constants.mWidth);
        assert(buffer.getHeight() >= constants.mHeight);
        assert(images.mLight.getWidth() >= constants.mWidth);
        assert(images.mLight.getHeight() >= constants.mHeight);
        assert(images.mComposed.getWidth() >= constants.mWidth);
        assert(images.mComposed.getHeight() >= constants.mHeight);

        DescriptorWrites writes(mPipeline);
        writes.image(Shaders::SPLIT_BLEND_BIND_LIGHT, images.mLight.describeStorage());
        writes.image(Shaders::SPLIT_BLEND_BIND_COMPOSED, images.mComposed.describeStorage());
        writes.image(Shaders::SPLIT_BLEND_BIND_MOTION, buffer.get(Channel::Motion).describeStorage());
        writes.image(Shaders::SPLIT_BLEND_BIND_STAGE_RECORD, buffer.getStageRecord().describeStorage());
        writes.image(Shaders::SPLIT_BLEND_BIND_UPSCALE_MASKS, buffer.get(Channel::UpscaleMasks).describeStorage());
        writes.buffer(Shaders::SPLIT_BLEND_BIND_TILES, buffer.getStageTiles().describe());

        bind(commands, mPipeline);
        pushDescriptors(commands, mPipeline, writes);
        mPipeline.push(commands, constants);
        buffer.dispatchOver(commands, Shaders::STAGE_LIST_WATER);
    }
}
