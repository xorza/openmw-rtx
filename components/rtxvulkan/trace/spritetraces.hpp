#pragma once

#include <cstdint>

#include <vulkan/vulkan_core.h>

#include <components/rtx/shaders/camera.h>

#include "tracetuple.hpp"

namespace Rtx
{
    class GpuTimer;
    class Image;
    class TraceInputs;
    class TraceKernels;
    struct VisibilityInputs;

    /// A launch over the bin's own table, an invocation a row of it. Set 0 stands pushed against the launches'
    /// layout (`TraceInputs::push`).
    struct SpriteLaunch
    {
        const TraceKernels& mKernels;

        /// The tuple the frame runs (`TraceKernels::tupleFor`).
        TraceTuple mTuple;

        /// How many rows the bin took: nothing is launched over none.
        std::uint32_t mCount = 0;

        /// Null where the run is not being timed.
        GpuTimer* mTimer = nullptr;
    };

    /// Zeroes, in the bin's own table, every falling sprite that stands under a roof — one ray straight up apiece,
    /// `spriteshelter.rgen`. After the frame's block is written and the bin took its sprites, and before the bin is
    /// recorded, so the shade counts no sheltered drop as a layer and the bin lists none. For a frame whose block
    /// says there is shelter in it (`VisibilityConstants::mShelterHeight`).
    void recordSpriteShelter(VkCommandBuffer commands, const SpriteLaunch& sprites);

    /// Writes a `Shaders::GpuEmitterFrame` for each emitter the bin took, `spriteemitters.rgen`. After the frame's
    /// block is written, which names the rows, and before the trace that reads them.
    void recordSpriteEmitters(VkCommandBuffer commands, const SpriteLaunch& emitters);

    /// What the puffs are composited with.
    struct PuffComposite
    {
        const TraceKernels& mKernels;
        const TraceInputs& mInputs;

        /// The trace whose puffs these are: its block is the one the trace wrote, so the bin is read from there.
        const VisibilityInputs& mTrace;

        /// The frame as it will be shown, in `GENERAL`.
        const Image& mShown;

        /// The frame's eyes as the trace cast them, at the traced extent; the composite is handed them on the
        /// shown grid.
        const Shaders::Eyes& mEyes;

        /// How much of `mShown` the picture is, from its corner: the whole of a frame's, and a picture's own size
        /// inside an image that may be larger.
        VkExtent2D mExtent{};

        GpuTimer* mTimer = nullptr;
    };

    /// Composites the puffs over the shown frame, in place, at the picture's own extent: the sprites' shape and the
    /// cloud shells marched there against the bin the trace binned over its own grid, and the sprites' light read off
    /// the layer the trace left in `Channel::Puffs`. After whatever denoised and upscaled the frame, because neither
    /// should touch a particle (`spritecomposite.rgen`).
    void recordSpriteComposite(VkCommandBuffer commands, const PuffComposite& what);
}
