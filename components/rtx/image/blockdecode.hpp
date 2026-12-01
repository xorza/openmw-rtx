#pragma once

#include <cstddef>
#include <cstdint>
#include <span>

#include "textureformat.hpp"

namespace Rtx
{
    /// **One BC7 block as its sixteen texels**, RGBA8 along rows from the top left: the one BC7 decoder, which every
    /// reader of a BC7 file's texels goes through. Exact, as BC7's integer decoding is by its spec, and a block of the
    /// reserved mode transparent black, as the spec and DirectXTex (`D3DX_BC7::Decode`) state.
    void decodeBc7(std::span<const std::byte, 16> block, std::span<std::uint8_t, 64> into);

    /// **One level of block-compressed texels as RGBA8, rows tight**, for a reader that shows them as
    /// they are: an interface image a mod ships compressed. The formats a file carries — BC1, BC2,
    /// BC3 and BC7, and as data BC4, read as grey, and BC5, as red and green — and the texels a level of
    /// `width` by `height` covers, the blocks past its edge cut off. False, writing nothing, for any
    /// other format, a level of no texels, or blocks short of the level.
    bool decodeBlocks(TextureFormat format, std::span<const std::byte> blocks, std::uint32_t width,
        std::uint32_t height, std::span<std::uint8_t> into);
}
