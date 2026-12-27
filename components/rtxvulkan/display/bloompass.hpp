#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include <vulkan/vulkan_core.h>

#include <components/rtxvulkan/device/lifetime/handles.hpp>
#include <components/rtxvulkan/device/memory/buffer.hpp>
#include <components/rtxvulkan/device/memory/image.hpp>
#include <components/rtxvulkan/pipeline/computepipeline.hpp>
#include <components/rtxvulkan/shaders/shared/bloom.h>

namespace Rtx
{
    class Device;
    class GpuTimer;

    /// What a lens does with the light that reached it: the frame's own brightness, spread through
    /// Jorge Jimenez's pyramid (*Next Generation Post Processing in Call of Duty: Advanced
    /// Warfare*) — a thirteen-tap halving per level, the frame's own a Karis average, and a nine-tap
    /// tent back up, mixed rather than added. No threshold, because a threshold is a brightness at
    /// which the veil switches on. This builds the pyramid and `TonePass` spreads it, so
    /// the composed frame a test reads back (`RendererProbe::readComposite`) stays the trace's own answer that a
    /// measurement can hand-compute.
    class BloomPass
    {
    public:
        explicit BloomPass(const Device& device);

        /// Builds a pyramid for a frame this size, if the last one was not this size. Before the
        /// first frame.
        void resize(std::uint32_t width, std::uint32_t height);

        /// Lets the pyramid go, until the next `resize`.
        void release() { mLevels.clear(); }

        /// What the pyramid for a frame this size takes of the device's memory.
        static VkDeviceSize bytesAt(const Device& device, std::uint32_t width, std::uint32_t height);

        /// Builds the pyramid out of `frame`, leaving `frame` as it found it.
        ///
        /// @param frame the finished frame in linear radiance, in `VK_IMAGE_LAYOUT_GENERAL`, at the
        ///        extent `resize` was told, with `VK_IMAGE_USAGE_SAMPLED_BIT`.
        /// @param exposure one float, what the curve scales a frame by, which the frame's own
        ///        halving weighs its squares with (`bloomHalved`); nought weighs them alike. Read
        ///        before anything recorded after this call writes it.
        void record(VkCommandBuffer commands, const Image& frame, const Buffer& exposure, GpuTimer* timer) const;

        /// The finest level, which after `record` holds the blur of every level under it — or null
        /// where the frame was too small to halve. Left in `VK_IMAGE_LAYOUT_GENERAL` and already
        /// ordered against a sampled read.
        const Image* getPyramid() const { return mLevels.empty() ? nullptr : &mLevels.front(); }

        /// How many halvings the last `resize` had room for, which is `BLOOM_LEVELS` for any frame
        /// anyone plays at and fewer for the small ones a test and a thumbnail render.
        std::size_t getLevelCount() const { return mLevels.size(); }

    private:
        /// Orders the level just written against the dispatch about to read it.
        void handOver(VkCommandBuffer commands, const Image& level) const;

        /// One dispatch: `source` sampled, `target` written, over `target`'s own extent, and a
        /// halving's `exposure` bound.
        void run(VkCommandBuffer commands, const ComputePipeline<Shaders::BloomConstants>& pipeline,
            const Image& source, const Image& target, const Buffer* exposure, float mix) const;

        const Device& mDevice;

        /// The two halvings' layout, and the spread's, which binds no exposure.
        PipelineLayout mHalveLayout;
        PipelineLayout mSpreadLayout;

        /// The frame's own halving, which takes the Karis average, and every halving after it.
        ComputePipeline<Shaders::BloomConstants> mFramePipeline;
        ComputePipeline<Shaders::BloomConstants> mHalvePipeline;
        ComputePipeline<Shaders::BloomConstants> mSpreadPipeline;

        /// Linear and clamped, which is what both kernels are counted in: every tap sits on a texel
        /// corner so one fetch reads four texels, and a tap that ran off the edge would otherwise
        /// wrap the far side of the frame into the near one's glow.
        Sampler mSampler;

        /// Finest first, each half the one before it. Empty until `resize`.
        std::vector<Image> mLevels;
    };
}
