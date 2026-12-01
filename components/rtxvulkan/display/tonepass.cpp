#include "tonepass.hpp"

#include <array>
#include <cassert>

#include <osg/Vec2f>

#include <components/rtx/renderer/framezone.hpp>
#include <components/rtx/shaders/look.h>
#include <components/rtxvulkan/device/gputimer.hpp>
#include <components/rtxvulkan/device/memory/formats.hpp>
#include <components/rtxvulkan/device/memory/image.hpp>
#include <components/rtxvulkan/pipeline/dispatch.hpp>
#include <components/rtxvulkan/pipeline/pipeline.hpp>
#include <components/rtxvulkan/shaders/shared/bloom.h>
#include <components/rtxvulkan/shaders/shared/tone.h>

namespace Rtx
{
    namespace
    {
        /// The frame in, the picture out, what the star field is drawn through, the one float the
        /// curve scales by, the bloom pyramid the lens is spread from, the one float the glare
        /// fader is laid on by, the surface the puffs' test reads, and what Night-Eye's lift is
        /// multiplied by. All pushed.
        constexpr std::array<VkDescriptorSetLayoutBinding, Shaders::TONE_BINDINGS> sBindings{
            computeBinding(Shaders::TONE_BIND_COLOUR, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE),
            computeBinding(Shaders::TONE_BIND_TARGET, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE),
            computeBinding(Shaders::TONE_BIND_BACKDROP, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE),
            computeBinding(Shaders::TONE_BIND_EXPOSURE, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER),
            computeBinding(Shaders::TONE_BIND_BLOOM, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER),
            computeBinding(Shaders::TONE_BIND_SUN_GLARE, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER),
            computeBinding(Shaders::TONE_BIND_SURFACE, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE),
            computeBinding(Shaders::TONE_BIND_LIFT, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER),
        };
    }

    TonePass::TonePass(const Device& device, const SetLayout& textureLayout)
        : mLayout(
              computeLayout<Shaders::ToneConstants>(device, sBindings, SharedSetLayouts{ .mTextures = &textureLayout }))
        , mPipeline(device, { .mLayout = mLayout, .mModule = "tone.comp.spv", .mName = "tone" })
        , mSampler(makeTargetSampler(device, "tone"))
        , mNoBloom(makeStandIn(device, toVulkanFormat(BLOOM_LEVEL), VK_IMAGE_USAGE_SAMPLED_BIT, "no-bloom"))
    {
    }

    void TonePass::record(VkCommandBuffer commands, const Tone& what, GpuTimer* timer) const
    {
        const GpuZone timed(timer, commands, FrameZone::Tone);

        const Image& colour = what.mColour;
        const Buffer& exposure = what.mExposure;
        const Buffer& sunGlare = what.mSunGlare;
        const Image& backdrop = what.mBackdrop;
        const Image& surface = what.mSurface;
        const Image* const bloom = what.mBloom;
        const VkDescriptorSet textures = what.mTextures;
        const Image& target = what.mTarget;
        Shaders::ToneConstants constants = what.mConstants;

        assert(constants.mCamera.mWidth <= target.getWidth() && constants.mCamera.mHeight <= target.getHeight());

        // Set from whether there is a pyramid, rather than asked of the caller. A strength with
        // no pyramid behind it is a sampled stand-in mixed into the picture, and the one place that
        // knows which was bound is here.
        const Image& spread = bloom != nullptr ? *bloom : mNoBloom;
        constants.mBloom = bloom != nullptr ? Shaders::BLOOM_STRENGTH : 0.0f;
        constants.mBloomTexel
            = osg::Vec2f(1.0f / static_cast<float>(spread.getWidth()), 1.0f / static_cast<float>(spread.getHeight()));

        DescriptorWrites writes(mPipeline);
        writes.image(Shaders::TONE_BIND_COLOUR, colour.describeStorage());
        writes.image(Shaders::TONE_BIND_TARGET, target.describeStorage());
        writes.image(Shaders::TONE_BIND_BACKDROP, backdrop.describeStorage());
        writes.buffer(Shaders::TONE_BIND_EXPOSURE, exposure.describe());
        writes.image(Shaders::TONE_BIND_BLOOM, spread.describeSampled(mSampler.get()));
        writes.buffer(Shaders::TONE_BIND_SUN_GLARE, sunGlare.describe());
        writes.image(Shaders::TONE_BIND_SURFACE, surface.describeStorage());
        writes.image(Shaders::TONE_BIND_LIFT, what.mLift.describeSampled(mSampler.get()));

        // The scene's textures before the launch and beside the pushed set, which the two are
        // independent of: a pushed set and a bound one only have to be in place by the dispatch.
        bindSets(commands, mPipeline, SharedSetBinds{ .mTextures = textures });

        dispatch(commands, mPipeline, writes, constants,
            Groups::covering(constants.mCamera.mWidth, constants.mCamera.mHeight, Shaders::TONE_WORKGROUP));
    }
}
