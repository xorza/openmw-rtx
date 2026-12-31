#include "texturecost.hpp"

#include <algorithm>
#include <array>
#include <cassert>

#include <components/rtx/image/texturedata.hpp>
#include <components/rtx/shaders/scene.h>
#include <components/rtxvulkan/device/bringup/formats.hpp>
#include <components/rtxvulkan/shaders/shared/bc7.h>

#include "blockchain.hpp"

namespace RtxVulkan {
namespace {
/// The texels of a chain from `width` by `height` to one texel.
VkDeviceSize chainTexels(const std::uint32_t width, const std::uint32_t height) {
    VkDeviceSize texels = 0;
    for (std::uint32_t level = 0; level < Rtx::levelsTo1x1(width, height); ++level) {
        texels += VkDeviceSize{ std::max(width >> level, 1u) } * std::max(height >> level, 1u);
    }
    return texels;
}
} // namespace

VkDeviceSize canvasBytes() {
    return chainTexels(Rtx::Shaders::GROUND_COMPOSITE_EXTENT, Rtx::Shaders::GROUND_COMPOSITE_EXTENT)
        * texelBytes(TEXTURE_WRITTEN_FORMAT);
}

VkDeviceSize canvasBlockBytes() {
    return BlockChain::of(
        Rtx::Shaders::GROUND_COMPOSITE_EXTENT, Rtx::Shaders::GROUND_COMPOSITE_EXTENT,
        Rtx::levelsTo1x1(Rtx::Shaders::GROUND_COMPOSITE_EXTENT, Rtx::Shaders::GROUND_COMPOSITE_EXTENT),
        Shaders::BC7_BLOCK_BYTES
    )
        .mBytes;
}

VkDeviceSize colourBytes() {
    return sizeof(std::array<float, 4>);
}
} // namespace RtxVulkan
