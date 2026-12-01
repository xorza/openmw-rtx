#pragma once

#include <cstdint>

#include <vulkan/vulkan_core.h>

#include <components/rtxvulkan/pipeline/computepipeline.hpp>
#include <components/rtxvulkan/shaders/shared/spritelight.h>

namespace Rtx
{
    class Device;
    class Image;

    /// A sprite texture's light bake, made on the device from the texture's alpha as the bake's
    /// slot arrives: `spritelight.comp`, which says what the bake is and why it is here and not on
    /// the host. One dispatch a level, into a chain shaped like the source's.
    class SpriteLightPass
    {
    public:
        explicit SpriteLightPass(const Device& device);

        /// Records stage `stage` (`SPRITE_LIGHT_ROWS`, then `SPRITE_LIGHT_COLUMNS`) of level `level` of `source`'s bake
        /// into `bake`. `source` is met as a texture the trace samples; `bake` is met where a dispatch reads and writes
        /// it, holds as many levels as `source`, and is readable and writable as storage at each. A stage reads what
        /// the stages before it wrote, so the caller orders each after the one before; a level reads `source` alone, so
        /// every level of every bake runs one stage without a barrier between.
        void recordStage(VkCommandBuffer commands, const Image& source, const Image& bake, std::uint32_t level,
            std::uint32_t stage) const;

    private:
        PipelineLayout mLayout;
        ComputePipeline<Shaders::SpriteLightConstants> mPipeline;
    };
}
