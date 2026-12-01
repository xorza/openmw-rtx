#pragma once

#include <cstdint>

#include <vulkan/vulkan_core.h>

#include <components/rtx/shaders/visibility.h>
#include <components/rtxvulkan/device/memory/buffer.hpp>
#include <components/rtxvulkan/pipeline/pipelinelayout.hpp>

#include "spritebin.hpp"
#include "tracesubject.hpp"

namespace Rtx
{
    class Device;
    class FogVolume;
    class GBuffer;
    class Image;
    class SetLayout;

    /// What every launch of one trace binds: its subject, and the chain's channels and air, which
    /// `TraceChain::record` names as it makes this. Whole from the moment it is made, and one value
    /// handed to every launch of the trace and to the display after it, so the chain's images
    /// cannot be handed to one launch and left out of the next.
    struct VisibilityInputs
    {
        TraceSubject mSubject;

        /// Where the trace leaves its channels, all in `VK_IMAGE_LAYOUT_GENERAL` and at least as
        /// large as the camera. Channels and not a picture, because the indirect term has to
        /// survive to the filter with the albedo still divided out.
        const GBuffer& mChannels;

        /// Where the air in front of this camera is integrated, before the trace reads it. Sized to
        /// the camera, as the channels are, and so the chain's and not the pass's.
        const FogVolume& mFogVolume;

        /// What the frame is shown at, one float (`TraceRecording::mExposure`): `GpuTables::mShownExposure`.
        const Buffer& mExposure;

        /// Where this trace's sprites and tiles are, off the bin the chain recording the trace owns and filled
        /// ahead of it: what the frame block binds, and what the display reads of the same trace after it.
        SpriteTables mSprites;

        /// Who reads the air this trace and whether the volume holds the trace before's, `Shaders::AIR_*`:
        /// the frame block's (`VisibilityConstants::mAir`), and what the air's passes run for.
        std::uint32_t mAir = 0;
    };

    /// Which of the trace's layouts a push is made against, and so which bind point it stands at.
    enum class TraceBind : std::uint8_t
    {
        /// The stages', compute.
        Stages,

        /// The launches', ray tracing.
        Launches,
    };

    /// The layouts every kernel of the trace is made against, one a push block.
    struct TraceLayouts
    {
        /// Compute: the stages', pushed `Shaders::StageConstants`.
        const PipelineLayout& mStages;

        /// Ray tracing: the launches', pushed nothing.
        const PipelineLayout& mLaunches;

        /// Ray tracing: the sprites' composite's, which binds the shown frame beside the rest and is pushed
        /// `Shaders::PuffConstants`.
        const PipelineLayout& mComposite;
    };

    /// Set 0 of every kernel of the trace: the frame's block, which outgrew what a push constant may carry, the
    /// two tables that belong to the sampler and the surface model, and the three layouts the kernels are made
    /// against. Everything a trace reads arrives at record time, so nothing is allocated a frame.
    ///
    /// **Pushed twice a trace and not once a dispatch**: every kernel of a bind point is made against the one
    /// layout, so what is pushed and bound for the first stands for the rest
    /// (`docs/architecture.md`, "A pipeline borrows its layout of the pass that made it").
    class TraceInputs
    {
    public:
        /// @param textures the layout of the bindless array a trace is handed at record time, because a pipeline
        ///        layout names every set it will ever see.
        /// @param channels the same, for the set a `GBuffer` hands over.
        /// @param volume the same again, for the set a `FogVolume` hands over.
        TraceInputs(
            const Device& device, const SetLayout& textures, const SetLayout& channels, const SetLayout& volume);

        TraceLayouts layouts() const
        {
            return TraceLayouts{ .mStages = mStages, .mLaunches = mLaunches, .mComposite = mComposite };
        }

        /// Where the blue-noise tile is, named for the next submit: what the frame block carries,
        /// and the tone pass's dither draws from.
        VkDeviceAddress getBlueNoise() const { return mBlueNoise.addressFor(); }

        /// Writes the frame's block: `constants` with what only the trace's owners know filled in — the tiles'
        /// widths, the lamps' grid, the froxel grid and where every table is, the bin's sprites among them. Before
        /// every launch of the trace.
        void write(VkCommandBuffer commands, const VisibilityInputs& inputs,
            const Shaders::VisibilityConstants& constants) const;

        /// Pushes set 0 and binds the three shared sets against `bind`'s layout, for every kernel of that bind
        /// point recorded until another layout is pushed there.
        void push(VkCommandBuffer commands, TraceBind bind, const VisibilityInputs& inputs) const;

        /// The same for the sprites' composite, with the frame it draws over, in `GENERAL`.
        void pushComposite(VkCommandBuffer commands, const VisibilityInputs& inputs, const Image& shown) const;

    private:
        Buffer mBlueNoise;
        Buffer mSpecularAlbedo;

        /// This frame's `VisibilityConstants`, on the device: a push constant until they passed
        /// 256 bytes. Written with `vkCmdUpdateBuffer`, which runs in queue order, so one buffer
        /// serves every frame.
        Buffer mConstants;

        PipelineLayout mStages;
        PipelineLayout mLaunches;
        PipelineLayout mComposite;
    };
}
