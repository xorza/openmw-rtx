#pragma once

#include <cstddef>
#include <span>

#include "blocktexels.hpp"
#include "colourblock.hpp"

namespace Pixels {
/// **Sixteen texels' colours as a BC1 block**, or as the half of a BC2 or BC3 block that is one, their alpha not looked
/// at: the two endpoints and the texels' choices that come nearest in squared RGB error, searched for as rgbcx does at
/// its level 10. Under `Bc1Palette::ThreeOrFour` in three colours where those come nearer; no colour is ever drawn as a
/// hole.
void encodeBc1(const BlockTexels& texels, Bc1Palette palette, std::span<std::byte, 8> into);

/// **BC1's colours as sixteen texels, each entry rounded to the nearest byte**, as a device samples it: opaque but for
/// a hole, which is transparent black.
void decodeBc1(std::span<const std::byte, 8> block, Bc1Palette palette, BlockTexels& into);
} // namespace Pixels
