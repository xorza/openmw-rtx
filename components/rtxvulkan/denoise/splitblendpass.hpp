#pragma once

#include <vulkan/vulkan_core.h>

#include <components/rtx/options/upscale.hpp>
#include <components/rtxvulkan/pipeline/computepipeline.hpp>
#include <components/rtxvulkan/shaders/shared/splitblend.h>

namespace Rtx
{
    class Device;
    class GBuffer;
    class Image;

    /// A split water pixel's light blended with its split neighbours', over the frame the cascade composed
    /// (`splitblend.comp`): the composite's blend for a frame the composite does not run on.
    class SplitBlendPass
    {
    public:
        /// @param masks whether the blend writes the masks the upscaler reads.
        SplitBlendPass(const Device& device, UpscaleMasks masks);

        struct Images
        {
            /// Every pixel's composed light where its field keeps it, as the cascade's composing level stored it
            /// beside the frame.
            const Image& mLight;

            /// The frame in its own order, writable by compute: written at the split pixels alone.
            const Image& mComposed;
        };

        /// Records the blend over the tiles `buffer` lists for the water's stage (`STAGE_LIST_WATER`), behind
        /// a dependency on what wrote the images and the list, which the caller records
        /// (`GBuffer::handToStage`).
        void record(VkCommandBuffer commands, const GBuffer& buffer, const Images& images,
            const Shaders::SplitBlendConstants& constants) const;

    private:
        PipelineLayout mLayout;
        ComputePipeline<Shaders::SplitBlendConstants> mPipeline;
    };
}
