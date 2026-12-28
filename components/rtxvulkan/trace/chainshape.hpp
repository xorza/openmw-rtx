#pragma once

#include <vulkan/vulkan_core.h>

#include <components/rtx/frame/renderprofile.hpp>
#include <components/rtx/options/upscale.hpp>
#include <components/rtxvulkan/frame/rendererfilter.hpp>
#include <components/rtxvulkan/frame/tracepast.hpp>

namespace Rtx
{
    /// Everything a chain's own images are sized and counted by: one value its owner states, which the chain, its
    /// channels and its histories read, and which says whether a chain that stands is the one asked for.
    struct ChainShape
    {
        /// The extent a trace fills, in pixels.
        VkExtent2D mExtent{};

        /// How wide the radiance channels and the frame composed from them are stored, the run's choice
        /// (`Rtx::RadianceWidth`).
        RadianceWidth mRadiance = RadianceWidth::Shown;

        /// Whether a trace keeps what it leaves for the next: the world's chain does, and the pictures', each
        /// traced with its past lost, does not.
        TracePast mPast = TracePast::Kept;

        /// Whether the renderer's filter can run on the chain, and so whether it holds the filter's images.
        RendererFilter mFilter = RendererFilter::Runs;

        /// Whether the trace writes the masks the upscaler reads, which the chain keeps whole or a texel wide by
        /// (`ChannelKeeping::mMasks`).
        UpscaleMasks mMasks = UpscaleMasks::Written;

        friend constexpr bool operator==(const ChainShape& a, const ChainShape& b)
        {
            return a.mExtent.width == b.mExtent.width && a.mExtent.height == b.mExtent.height
                && a.mRadiance == b.mRadiance && a.mPast == b.mPast && a.mFilter == b.mFilter && a.mMasks == b.mMasks;
        }
    };
}
