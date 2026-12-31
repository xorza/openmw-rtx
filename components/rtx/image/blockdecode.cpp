#include "blockdecode.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>

#include <components/rtx/blockcodec/bc1.hpp>
#include <components/rtx/blockcodec/bc7.hpp>
#include <components/rtx/blockcodec/blockalpha.hpp>
#include <components/rtx/blockcodec/blocktexels.hpp>
#include <components/rtx/blockcodec/colourblock.hpp>

#include "textureformat.hpp"

namespace Rtx {
namespace {
void setChannel(BlockTexels& texels, const std::size_t channel, const BlockAlpha& values) {
    for (std::size_t texel = 0; texel < values.size(); ++texel) {
        texels[texel * 4 + channel] = values[texel];
    }
}

/// One block of `format` into sixteen texels; false for a format this does not decode. `block` is as long as
/// the format's blocks are.
bool decodeBlock(const TextureFormat format, const std::span<const std::byte> block, BlockTexels& into) {
    BlockAlpha values;
    switch (format) {
        case TextureFormat::Bc1RgbaSrgb:
        case TextureFormat::Bc1RgbaUnorm:
            decodeBc1(block.first<8>(), Bc1Palette::ThreeOrFour, into);
            return true;
        case TextureFormat::Bc2Srgb:
        case TextureFormat::Bc2Unorm:
            decodeBc1(block.last<8>(), Bc1Palette::FourColours, into);
            decodeBc2Alpha(block.first<8>(), values);
            setChannel(into, 3, values);
            return true;
        case TextureFormat::Bc3Srgb:
        case TextureFormat::Bc3Unorm:
            decodeBc1(block.last<8>(), Bc1Palette::FourColours, into);
            decodeBc3Alpha(block.first<8>(), values);
            setChannel(into, 3, values);
            return true;
        case TextureFormat::Bc4Unorm:
            into.fill(255);
            decodeBc3Alpha(block.first<8>(), values);
            setChannel(into, 0, values);
            setChannel(into, 1, values);
            setChannel(into, 2, values);
            return true;
        case TextureFormat::Bc5Unorm:
            for (std::size_t texel = 0; texel < 16; ++texel) {
                into[texel * 4 + 2] = 0;
                into[texel * 4 + 3] = 255;
            }
            decodeBc3Alpha(block.first<8>(), values);
            setChannel(into, 0, values);
            decodeBc3Alpha(block.last<8>(), values);
            setChannel(into, 1, values);
            return true;
        case TextureFormat::Bc7Srgb:
        case TextureFormat::Bc7Unorm:
            decodeBc7(block.first<16>(), into);
            return true;
        default:
            return false;
    }
}
} // namespace

bool decodeBlocks(
    const TextureFormat format,
    const std::span<const std::byte> blocks,
    const std::uint32_t width,
    const std::uint32_t height,
    const std::span<std::uint8_t> into
) {
    // A level of no texels has no first block to tell the format by.
    if (format == TextureFormat::Unnamed || width == 0 || height == 0) {
        return false;
    }
    const std::uint32_t across = (width + 3) / 4;
    const std::uint32_t down = (height + 3) / 4;
    const TexelLayout layout = layoutOf(format);
    const std::size_t blockBytes = layout.mBytes;
    if (layout.mSide != 4 || blocks.size() < layout.levelBytes(width, height)
        || into.size() < std::size_t{ width } * height * 4) {
        return false;
    }

    BlockTexels texels{};
    for (std::uint32_t by = 0; by < down; ++by) {
        for (std::uint32_t bx = 0; bx < across; ++bx) {
            // A format this does not decode is refused at the level's first block, before a texel is written.
            if (!decodeBlock(
                    format, blocks.subspan((std::size_t{ by } * across + bx) * blockBytes, blockBytes), texels
                )) {
                return false;
            }
            const std::uint32_t columns = std::min(4u, width - bx * 4);
            for (std::uint32_t row = 0; row < 4 && by * 4 + row < height; ++row) {
                std::memcpy(
                    into.data() + ((std::size_t{ by } * 4 + row) * width + static_cast<std::size_t>(bx) * 4) * 4,
                    texels.data() + std::size_t{ row } * 16, std::size_t{ columns } * 4
                );
            }
        }
    }
    return true;
}
} // namespace Rtx
