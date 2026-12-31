#pragma once

#include <cstddef>
#include <cstdint>
#include <span>

#include "blocktexels.hpp"

namespace Pixels {
/// The modes a search may take. `Every` is 1 and 6 for an opaque block, and 5, 6 and 7 for one with an alpha; a normal
/// map's block is made in one mode alone, 5 where it holds a height and 6 where it does not.
enum class Bc7Modes : std::uint8_t { Every, Mode5Alone, Mode6Alone };

/// What a search holds a texel's error in: luma and its two chromas, as a colour is seen, or each channel alike.
enum class Bc7Error : std::uint8_t { LumaAndChroma, EachChannel };

/// **Sixteen texels as a BC7 block**, in the mode and with the endpoints that come nearest, searched for as bc7enc
/// does.
void encodeBc7(const BlockTexels& texels, Bc7Modes modes, Bc7Error error, std::span<std::byte, 16> into);

/// **One BC7 block as its sixteen texels**: the one BC7 decoder, which every reader of a BC7 file's texels goes
/// through. Exact, as BC7's integer decoding is by its spec, and a block of the reserved mode transparent black, as the
/// spec and DirectXTex (`D3DX_BC7::Decode`) state.
void decodeBc7(std::span<const std::byte, 16> block, BlockTexels& into);
} // namespace Pixels
