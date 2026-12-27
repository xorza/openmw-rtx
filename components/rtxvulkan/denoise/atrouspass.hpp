#pragma once

#include <optional>

#include <vulkan/vulkan_core.h>

#include <components/rtx/options/upscale.hpp>
#include <components/rtxvulkan/device/memory/image.hpp>
#include <components/rtxvulkan/pipeline/computepipeline.hpp>
#include <components/rtxvulkan/shaders/shared/atrous.h>

#include "denoiseframe.hpp"
#include "denoisehistory.hpp"

namespace Rtx
{
    class Device;
    class GBuffer;
    class GpuTimer;

    /// The denoiser: a few edge-stopping wavelet levels over the indirect channel and its fill,
    /// borrowing samples sideways from neighbours on the same surface because there is no time for
    /// enough bounces per pixel. Legitimate because the trace demodulated: this filters light, and
    /// the texture is multiplied back in afterwards. The sky, water and fog were resolved into
    /// `direct` and pass this by.
    class AtrousPass
    {
    public:
        /// @param masks whether the composing level writes the masks the upscaler reads.
        AtrousPass(const Device& device, UpscaleMasks masks);

        /// Where the last level left the bounce and its fill.
        struct Filtered
        {
            const Image& mIndirect;
            const Image& mFill;
        };

        /// What the last level composes the frame from where it composes (`atrouscompose.comp`),
        /// beside the channels and its own answer: the other filters' answers — the lobe's, the
        /// layers', and each shadow field's, or null where the field did not run — and whether a
        /// surface can have a lobe (`CompositeConstants::mLobed`); where the frame goes, in its
        /// own order, writable by compute; and whether its water splits pixels, whose blend reads the
        /// composed light out of the narrow scratch (`AtrousConstants::mSplits`).
        struct Composing
        {
            const Image& mComposed;
            const Image& mSpecular;
            const Image& mPane;
            const Image* mSkyShadow;
            const Image* mLampShadow;
            bool mLobed;
            bool mSplits;
        };

        /// Runs every level, or the first alone where no bounce is traced, and returns the images the
        /// result ended up in, because the levels alternate and a copy back would be bandwidth spent on
        /// tidiness: a frame that sums, which the composite composes.
        ///
        /// @param images the accumulator's: its blends of this frame's bounce and fill, with the bounce's
        ///        variance that turns a brightness difference into an edge or into noise, are the first
        ///        level's input; the colour and fill histories are what the first level writes for the
        ///        accumulator's next frame (SVGF's feedback); the scratches are the ping-pong's other half.
        /// @param buffer handed over, so the trace's writes are visible. Only the surface is read
        ///        from it.
        /// @param frame whose two eyes the edge tests rebuild the trace's rays through.
        Filtered record(VkCommandBuffer commands, const DenoiseHistory::AccumulateImages& images, const GBuffer& buffer,
            const DenoiseFrame& frame, GpuTimer* timer) const;

        /// `record`, whose last level composes the frame into `composing.mComposed`, from
        /// `CHANNEL_DIRECT` and the filters' answers, in place of its own answer: the caller has
        /// ordered the composed image for the write, and orders it for what reads it next.
        void recordComposing(VkCommandBuffer commands, const DenoiseHistory::AccumulateImages& images,
            const GBuffer& buffer, const DenoiseFrame& frame, const Composing& composing, GpuTimer* timer) const;

    private:
        /// The levels of `record` and of `recordComposing`, which hands `composing`; the answer where
        /// nothing composed.
        std::optional<Filtered> recordLevels(VkCommandBuffer commands, const DenoiseHistory::AccumulateImages& images,
            const GBuffer& buffer, const DenoiseFrame& frame, const Composing* composing, GpuTimer* timer) const;

        /// A level's layout, and a composing level's, which binds the composite's channels beside it.
        PipelineLayout mLayout;
        PipelineLayout mComposingLayout;

        /// The first level, wide, and every level after it, narrow (`ATROUS_WIDE`).
        ComputePipeline<Shaders::AtrousConstants> mWide;
        ComputePipeline<Shaders::AtrousConstants> mNarrow;

        /// The wide level of a frame with no bounce, which keeps no fill apart from its light.
        ComputePipeline<Shaders::AtrousConstants> mWideNoFill;

        /// The last level where it composes the frame, a narrow level with the composite's channels.
        ComputePipeline<Shaders::AtrousConstants> mComposing;

        /// The one level of a frame with no bounce, where it composes: the wide level, which writes
        /// the accumulator's feedback as well.
        ComputePipeline<Shaders::AtrousConstants> mWideComposing;

        /// What a shadow field that did not run is bound as, which the composing level never reads.
        Image mNoShadow;
    };
}
