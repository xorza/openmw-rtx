#include "compositepass.hpp"

#include <array>
#include <cassert>
#include <cstdint>

#include <components/rtx/renderer/channel.hpp>
#include <components/rtx/renderer/framezone.hpp>
#include <components/rtxvulkan/device/bringup/formats.hpp>
#include <components/rtxvulkan/device/device.hpp>
#include <components/rtxvulkan/device/diagnostics/gputimer.hpp>
#include <components/rtxvulkan/device/memory/image.hpp>
#include <components/rtxvulkan/device/queue/imageread.hpp>
#include <components/rtxvulkan/frame/gbuffer.hpp>
#include <components/rtxvulkan/pipeline/dispatch.hpp>
#include <components/rtxvulkan/shaders/shared/composite.h>
#include <components/rtxvulkan/shaders/shared/shadow.h>

namespace Rtx
{
    namespace
    {
        /// The channels in, the frame written, the shadow denoiser's two answers and the running
        /// sum — all storage images, all pushed.
        constexpr std::array<VkDescriptorSetLayoutBinding, Shaders::COMPOSITE_BINDINGS> sBindings
            = computeBindings<Shaders::COMPOSITE_BINDINGS>(VK_DESCRIPTOR_TYPE_STORAGE_IMAGE);

        ComputePipeline<Shaders::CompositeConstants> makeComposite(
            const Device& device, const PipelineLayout& layout, const UpscaleMasks masks)
        {
            std::array<std::uint32_t, Shaders::COMPOSITE_SPEC_COUNT> specialization{};
            specialization[Shaders::COMPOSITE_SPEC_UPSCALE_MASKS] = masks == UpscaleMasks::Written ? VK_TRUE : VK_FALSE;
            return ComputePipeline<Shaders::CompositeConstants>(device,
                { .mLayout = layout,
                    .mModule = "composite.comp.spv",
                    .mName = "composite",
                    .mSpecialization = specialization });
        }
    }

    CompositePass::CompositePass(const Device& device, const UpscaleMasks masks)
        : mLayout(computeLayout<Shaders::CompositeConstants>(device, sBindings))
        , mPipeline(makeComposite(device, mLayout, masks))
        , mNoSum(
              makeStandIn(device.getPool(), toVulkanFormat(COMPOSITE_SUM_FORMAT), VK_IMAGE_USAGE_STORAGE_BIT, "no-sum"))
        , mNoShadow(
              makeStandIn(device.getPool(), toVulkanFormat(SHADOW_VISIBILITY), VK_IMAGE_USAGE_STORAGE_BIT, "no-shadow"))
    {
    }

    void CompositePass::record(VkCommandBuffer commands, const GBuffer& buffer, const Denoised& denoised,
        const Image* sum, Shaders::CompositeConstants constants, const Image& composed, GpuTimer* timer) const
    {
        const GpuZone timed(timer, commands, FrameZone::Composite);

        assert(constants.mShadowed == 0 && "the shadow is the denoiser's to say, and not the caller's");
        constants.mShadowed = (denoised.mSkyShadow != nullptr ? Shaders::COMPOSITE_SHADOWED_SKY : 0u)
            | (denoised.mLampShadow != nullptr ? Shaders::COMPOSITE_SHADOWED_LAMPS : 0u);

        const Image& indirect = denoised.mIndirect;
        const Image& fill = denoised.mFill;
        const Image& specular = denoised.mSpecular;
        const Image& pane = denoised.mPane;
        assert(buffer.getWidth() >= constants.mWidth);
        assert(buffer.getHeight() >= constants.mHeight);
        assert(indirect.getWidth() >= constants.mWidth);
        assert(indirect.getHeight() >= constants.mHeight);
        assert(fill.getWidth() >= constants.mWidth);
        assert(fill.getHeight() >= constants.mHeight);
        assert(specular.getWidth() >= constants.mWidth);
        assert(specular.getHeight() >= constants.mHeight);
        assert(pane.getWidth() >= constants.mWidth);
        assert(pane.getHeight() >= constants.mHeight);
        assert(composed.getWidth() >= constants.mWidth);
        assert(composed.getHeight() >= constants.mHeight);

        // A sum has to cover the frame it is a sum of; a stand-in never read does not.
        assert(constants.mAccumulate == 0 || sum != nullptr);
        if (sum != nullptr)
        {
            assert(sum->getWidth() >= constants.mWidth);
            assert(sum->getHeight() >= constants.mHeight);
        }

        // The real sum is the caller's to order; the stand-in is touched by one composite a
        // command buffer, and the head barrier `CommandPool::begin` recorded orders that after the
        // last one.
        const Image& bound = sum != nullptr ? *sum : mNoSum;
        const Image& skyShadow = denoised.mSkyShadow != nullptr ? *denoised.mSkyShadow : mNoShadow;
        const Image& lampShadow = denoised.mLampShadow != nullptr ? *denoised.mLampShadow : mNoShadow;

        DescriptorWrites writes(mPipeline);
        writes.image(Shaders::COMPOSITE_BIND_DIRECT, buffer.get(Channel::Direct).describeStorage());
        writes.image(Shaders::COMPOSITE_BIND_INDIRECT, indirect.describeStorage());
        writes.image(Shaders::COMPOSITE_BIND_ALBEDO, buffer.get(Channel::Albedo).describeStorage());
        writes.image(Shaders::COMPOSITE_BIND_SUM, bound.describeStorage());
        writes.image(Shaders::COMPOSITE_BIND_SHADOWED, buffer.get(Channel::Shadowed).describeStorage());
        writes.image(Shaders::COMPOSITE_BIND_SHADOW, skyShadow.describeStorage());
        writes.image(Shaders::COMPOSITE_BIND_SPECULAR, specular.describeStorage());
        writes.image(Shaders::COMPOSITE_BIND_PANE, pane.describeStorage());
        writes.image(Shaders::COMPOSITE_BIND_PANE_ALBEDO, buffer.get(Channel::PaneAlbedo).describeStorage());
        writes.image(Shaders::COMPOSITE_BIND_FILL, fill.describeStorage());
        writes.image(Shaders::COMPOSITE_BIND_AMBIENT_ALBEDO, buffer.get(Channel::AmbientAlbedo).describeStorage());
        writes.image(Shaders::COMPOSITE_BIND_SPECULAR_ALBEDO, buffer.get(Channel::SpecularAlbedo).describeStorage());
        writes.image(Shaders::COMPOSITE_BIND_LAMPED, buffer.get(Channel::Lamped).describeStorage());
        writes.image(Shaders::COMPOSITE_BIND_LAMP_SHADOW, lampShadow.describeStorage());
        writes.image(Shaders::COMPOSITE_BIND_COMPOSED, composed.describeStorage());
        writes.image(Shaders::COMPOSITE_BIND_MOTION, buffer.get(Channel::Motion).describeStorage());
        writes.image(Shaders::COMPOSITE_BIND_STAGE_RECORD, buffer.getStageRecord().describeStorage());
        writes.image(Shaders::COMPOSITE_BIND_UPSCALE_MASKS, buffer.get(Channel::UpscaleMasks).describeStorage());
        writes.image(Shaders::COMPOSITE_BIND_LAMPED_SHARE, buffer.get(Channel::LampedShare).describeStorage());
        writes.image(Shaders::COMPOSITE_BIND_LIFT, buffer.get(Channel::Lift).describeStorage());

        dispatch(commands, mPipeline, writes, constants,
            Groups::covering(constants.mWidth, constants.mHeight, Shaders::COMPOSITE_WORKGROUP));
    }
}
