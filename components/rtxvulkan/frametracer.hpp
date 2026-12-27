#pragma once

#include <cstdint>
#include <span>
#include <vector>

#include <vulkan/vulkan_core.h>

#include <components/rtx/frame/renderprofile.hpp>
#include <components/rtx/options/upscale.hpp>
#include <components/rtx/renderer/renderer.hpp>
#include <components/rtxvulkan/device/memory/imagearena.hpp>
#include <components/rtxvulkan/trace/tracechain.hpp>
#include <components/rtxvulkan/upscale/upscaler.hpp>

namespace Rtx
{
    class Device;
    struct TracePasses;

    /// The world's frame's targets on the device: its chain and the arena the chain and the upscaler use
    /// inside one stretch of a frame, laid over each other, made, measured and let go of as
    /// `PictureTracer` keeps a picture's. The frame's record is the renderer's
    /// (`VulkanRenderer::traceFrame`), which orders the parts it owns. The upscaler is the
    /// renderer's, handed in at each call that places or measures it: it is made before the trace's
    /// kernels, which are specialized on the masks it reads.
    class FrameTracer
    {
    public:
        /// @param passes what the chain traces with, which outlives it.
        FrameTracer(const Device& device, const TracePasses& passes);

        /// What the frame's targets stand at: the chain's shape, the extent the frame is shown at, the mode the
        /// upscaler runs at, and the most bounce rays a frame traces, which the chain's stage images are counted by.
        struct Shape
        {
            ChainShape mChain;
            VkExtent2D mOutput{};
            Upscale mUpscale{};
            std::uint32_t mBounceRays = 1;
        };

        /// The shape of a frame traced at `render` and shown at `output` under `profile`, beside `upscaler`.
        static Shape shapeOf(
            VkExtent2D render, VkExtent2D output, const RenderProfile& profile, const Upscaler& upscaler);

        /// What a frame of `shape` uses inside one stretch of it, which its arena places: the chain's shared
        /// images, then the upscaler's where the mode upscales.
        static void declare(const Shape& shape, const Upscaler& upscaler, std::vector<ArenaImage>& into);

        /// What the chain, the arena of `declared` and the upscaler where the mode upscales take of
        /// the device at `shape`.
        static VkDeviceSize bytesAt(
            const Device& device, const Shape& shape, const Upscaler& upscaler, std::span<const ArenaImage> declared);

        /// The one answer to what a move to `shape` moved, with the arena `declared`, which every part
        /// that keeps something across it is handed: the extents against the last `resize`'s, and what
        /// is made again (the chain of another shape, the upscaler at other extents or a mode turned it
        /// off, the arena where its declarations moved). A part made again is let go first (`release`).
        struct Moves
        {
            /// The traced extent, and the shown one, where they differ from the last `resize`'s: no
            /// history reprojects across either.
            bool mRenderExtent = false;
            bool mOutputExtent = false;

            bool mTrace = false;
            bool mUpscaler = false;
            bool mArena = false;

            /// Whether the frame after has no frame before it to reproject against: an extent moved, or the chain
            /// is made again, whose histories and whose air's volume start empty. **The chain too, at extents that
            /// stand**: where the upscaler filters the light, Native against Off changes who filters and so makes
            /// the chain again, and the air blended a volume cleared to nought as its past, dark for some twenty
            /// frames.
            constexpr bool losesPast() const { return mRenderExtent || mOutputExtent || mTrace; }
        };
        Moves movesTo(const Shape& shape, const std::vector<ArenaImage>& declared, const Upscaler& upscaler) const;

        /// Whether letting go of what `moves` makes again lets go of anything that stands, which the
        /// device is drained of first.
        bool releases(const Moves& moves) const
        {
            return moves.mTrace || moves.mUpscaler || (moves.mArena && !mArena.isEmpty());
        }

        /// Lets go of what `moves` makes again, the device drained of what read it.
        void release(const Moves& moves, Upscaler& upscaler);

        /// Makes the arena of `declared` and places the chain and, where the mode upscales, the
        /// upscaler in it, where `moves` says the declarations moved: the chain writes its sets anew,
        /// and a set a frame in flight reads is not written. After `release(moves)`.
        void resize(const Moves& moves, const Shape& shape, std::vector<ArenaImage>&& declared, Upscaler& upscaler);

        TraceChain& getChain() { return mChain; }
        const TraceChain& getChain() const { return mChain; }

    private:
        const Device& mDevice;

        /// Before the two that place their images in it, which go first.
        ImageArena mArena;
        std::vector<ArenaImage> mDeclared;

        /// What the last `resize` was to, which `movesTo` measures against: of no extent before the first.
        Shape mShape{};

        TraceChain mChain;
    };
}
