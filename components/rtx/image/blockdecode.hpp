#pragma once

#include <array>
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

    /// The sixteen alphas of one block, counting along rows from the top left, which is the order every block
    /// format indexes by.
    using BlockAlpha = std::array<std::uint8_t, 16>;

    /// **BC2's alpha**: four bits a texel, sixteen of them in the block's first eight bytes. Widened by seventeen
    /// rather than by shifting four places, so that fifteen lands on 255 and not on 240 — the difference is whether a
    /// fully opaque texel reads as fully opaque.
    void decodeBc2Alpha(std::span<const std::byte, 8> alpha, BlockAlpha& into);

    /// **BC3's alpha, the one reader of it**, for the cover (`AlphaImage`) and for `decodeBlocks`: two endpoints and
    /// sixteen three-bit indices into a palette built from them. Which palette depends on the order the endpoints are
    /// stored in, exactly as BC1's colour does: descending gives eight interpolated values, ascending gives six and
    /// spends the last two entries on nought and full. A decoder that assumed one of them reads every texel of half
    /// the blocks wrong.
    ///
    /// **Each interpolated entry rounded to the nearest byte**, as a device samples it: the format states the mean in
    /// exact arithmetic, and `widenChannel` rounds the same way. rgbcx floors it, a step below on some entries, which
    /// is why BC3 is not read through it.
    void decodeBc3Alpha(std::span<const std::byte, 8> alpha, BlockAlpha& into);

    /// **One level of block-compressed texels as RGBA8, rows tight**, for a reader that shows them as
    /// they are: an interface image a mod ships compressed. The formats a file carries — BC1, BC2,
    /// BC3 and BC7, and as data BC4, read as grey, and BC5, as red and green — and the texels a level of
    /// `width` by `height` covers, the blocks past its edge cut off. BC2's and BC3's colour is four colours whatever
    /// the endpoints' order, and their alpha the two readers' above. False, writing nothing, for any
    /// other format, a level of no texels, or blocks short of the level.
    bool decodeBlocks(TextureFormat format, std::span<const std::byte> blocks, std::uint32_t width,
        std::uint32_t height, std::span<std::uint8_t> into);
}
