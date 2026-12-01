#include "temporallayerpass.hpp"

#include <array>
#include <cassert>
#include <cstddef>

#include <components/rtx/shaders/camera.h>
#include <components/rtxvulkan/frame/gbuffer.hpp>
#include <components/rtxvulkan/pipeline/dispatch.hpp>
#include <components/rtxvulkan/shaders/shared/historyclamp.h>

namespace Rtx
{
    namespace
    {
        constexpr std::array<VkDescriptorSetLayoutBinding, Shaders::TEMPORAL_LAYER_BINDINGS> sBindings
            = computeBindings<Shaders::TEMPORAL_LAYER_BINDINGS>(VK_DESCRIPTOR_TYPE_STORAGE_IMAGE);

        /// A row a `TemporalLayer`, in its order. The glossy layer stands on the surface the trace
        /// hit; the pane on the layer's own surface and motion, which the trace keeps for it.
        constexpr std::array<TemporalLayerRow, 2> sRows{ {
            { .mModule = "specular.comp.spv",
                .mName = "specular",
                .mSampled = Channel::Specular,
                .mSurface = Channel::Surface,
                .mMotion = Channel::Motion,
                .mClampLayer = Shaders::HISTORY_CLAMP_GLOSSY },
            { .mModule = "pane.comp.spv",
                .mName = "pane",
                .mSampled = Channel::Pane,
                .mSurface = Channel::PaneSurface,
                .mMotion = Channel::PaneMotion,
                .mClampLayer = Shaders::HISTORY_CLAMP_PANE },
        } };
    }

    TemporalLayerPass::TemporalLayerPass(const Device& device, const TemporalLayer layer)
        : mRow(sRows[static_cast<std::size_t>(layer)])
        , mLayout(computeLayout<Shaders::TemporalLayerConstants>(device, sBindings))
        , mPipeline(device, { .mLayout = mLayout, .mModule = mRow.mModule, .mName = mRow.mName })
    {
    }

    void TemporalLayerPass::record(VkCommandBuffer commands, const DenoiseHistory::LayerImages& images,
        const GBuffer& buffer, const DenoiseFrame& frame) const
    {
        const Shaders::Camera& camera = frame.mSampled.mEyes.mWorld;
        assert(images.mMean.getWidth() >= camera.mWidth);
        assert(images.mMean.getHeight() >= camera.mHeight);

        DescriptorWrites writes(mPipeline);
        writes.image(Shaders::TEMPORAL_LAYER_BIND_SAMPLED, buffer.get(mRow.mSampled).describeStorage());
        writes.image(Shaders::TEMPORAL_LAYER_BIND_SURFACE, buffer.get(mRow.mSurface).describeStorage());
        writes.image(Shaders::TEMPORAL_LAYER_BIND_MOTION, buffer.get(mRow.mMotion).describeStorage());
        writes.image(Shaders::TEMPORAL_LAYER_BIND_HELD_SURFACE, buffer.getHeld(mRow.mSurface).describeStorage());
        writes.image(Shaders::TEMPORAL_LAYER_BIND_MEAN_BEFORE, images.mMeanBefore.describeStorage());
        writes.image(Shaders::TEMPORAL_LAYER_BIND_MEAN, images.mMean.describeStorage());
        writes.image(Shaders::TEMPORAL_LAYER_BIND_FAST_BEFORE, images.mFast.describeStorage());
        writes.image(Shaders::TEMPORAL_LAYER_BIND_FAST_BLENDED, images.mFastBlended.describeStorage());

        const Shaders::TemporalLayerConstants constants{
            .mHistory = frame.history(images.mFresh),
            .mHistoryFrames = frame.mLayerHistoryFrames,
        };
        dispatch(commands, mPipeline, writes, constants,
            Groups::covering(camera.mWidth, camera.mHeight, Shaders::TEMPORAL_LAYER_WORKGROUP));
    }
}
