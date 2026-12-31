#pragma once

#include <cstddef>
#include <cstdint>
#include <span>

#include "textureformat.hpp"

namespace Pixels {
/// **One level of block-compressed texels as RGBA8, rows tight**, for a reader that shows them as
/// they are: an interface image a mod ships compressed. The formats a file carries — BC1, BC2,
/// BC3 and BC7, and as data BC4, read as grey, and BC5, as red and green — and the texels a level of
/// `width` by `height` covers, the blocks past its edge cut off. BC2's and BC3's colour is four colours whatever
/// the endpoints' order. False, writing nothing, for any
/// other format, a level of no texels, or blocks short of the level.
bool decodeBlocks(
    TextureFormat format,
    std::span<const std::byte> blocks,
    std::uint32_t width,
    std::uint32_t height,
    std::span<std::uint8_t> into
);
} // namespace Pixels
