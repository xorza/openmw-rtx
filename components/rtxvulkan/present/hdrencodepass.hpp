#pragma once

#include <cstdint>

#include <vulkan/vulkan_core.h>

#include <components/rtxvulkan/device/memory/buffer.hpp>
#include <components/rtxvulkan/pipeline/computepipeline.hpp>
#include <components/rtxvulkan/shaders/shared/hdr.h>

namespace Rtx
{
    class Device;
    class Image;
    struct HdrDisplay;

    /// The shown frame rewritten in place as an HDR10 display takes it, between the interface and the blit
    /// (`hdrencode.comp`).
    class HdrEncodePass
    {
    public:
        /// Submits and waits, for the dither's tile.
        explicit HdrEncodePass(const Device& device);

        /// @param shown the frame, in `PresentTarget::formatOf(PictureRange::Hdr)` and `Use::sComputeReadWrite`.
        /// @param present the present's count, which turns the dither.
        void record(
            VkCommandBuffer commands, const Image& shown, const HdrDisplay& display, std::uint32_t present) const;

    private:
        Buffer mBlueNoise;
        PipelineLayout mLayout;
        ComputePipeline<Shaders::HdrEncodeConstants> mPipeline;
    };
}
