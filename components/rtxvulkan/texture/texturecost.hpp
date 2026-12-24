#pragma once

#include <vulkan/vulkan_core.h>

namespace Rtx
{
    /// The bytes one canvas a scene's composites of a kind are baked on takes: a chain, four bytes a texel
    /// (`GroundCompositePass::makeCanvas`). Made once, with the scene's first composite of the kind.
    VkDeviceSize canvasBytes();

    /// The bytes of the blocks every composite of a scene is encoded through: one chain's
    /// (`GroundCompositePass::makeBlocks`). Made once, with the scene's first composite.
    VkDeviceSize canvasBlockBytes();

    /// The bytes of a texture of one colour, its one texel.
    VkDeviceSize colourBytes();
}
