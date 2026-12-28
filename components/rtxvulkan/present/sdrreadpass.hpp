#pragma once

#include <vulkan/vulkan_core.h>

#include <components/rtxvulkan/pipeline/computepipeline.hpp>
#include <components/rtxvulkan/shaders/shared/hdr.h>

namespace Rtx
{
    class Buffer;
    class Device;
    class Image;

    /// What the curve that made a picture was told of the display and by the player.
    struct PictureCurve
    {
        /// The brightest the display shows over white: one in SDR.
        float mHeadroom;

        /// One over the player's gamma.
        float mInverseGamma;
    };

    /// An HDR picture written into host memory as the bytes an SDR picture's copy holds (`sdrread.comp`).
    class SdrReadPass
    {
    public:
        explicit SdrReadPass(const Device& device);

        /// Ordered for the host's read. Straight into the buffer, so the copy costs no image of the picture's size.
        /// @param picture in `PresentTarget::formatOf(PictureRange::Hdr)` and `Use::sComputeRead`.
        /// @param curve what made the picture, at a headroom over one.
        /// @param into four bytes a pixel at least, addressable.
        void record(
            VkCommandBuffer commands, const Image& picture, const PictureCurve& curve, const Buffer& into) const;

    private:
        PipelineLayout mLayout;
        ComputePipeline<Shaders::SdrReadConstants> mPipeline;
    };
}
