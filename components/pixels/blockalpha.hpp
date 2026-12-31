#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

#include "blocktexels.hpp"

namespace Pixels {
/// The sixteen alphas of one block, along rows from the top left.
using BlockAlpha = std::array<std::uint8_t, 16>;

/// Sixteen texels' alpha as BC2 holds it, each to the nearest of sixteen.
void encodeBc2Alpha(const BlockTexels& texels, std::span<std::byte, 8> into);

/// Sixteen texels' alpha as BC3 holds it: the least and the greatest for its endpoints, and each texel the nearest of
/// the eight between.
void encodeBc3Alpha(const BlockTexels& texels, std::span<std::byte, 8> into);

/// **BC2's alpha**: four bits a texel, sixteen of them in the block's first eight bytes. Widened by seventeen
/// rather than by shifting four places, so that fifteen lands on 255 and not on 240 — the difference is whether a
/// fully opaque texel reads as fully opaque.
void decodeBc2Alpha(std::span<const std::byte, 8> block, BlockAlpha& into);

/// **BC3's alpha, the one reader of it, and of BC4 and each half of BC5, which are the same block**: two endpoints
/// and sixteen three-bit indices into a palette built from them. Which palette depends on the order the endpoints are
/// stored in, exactly as BC1's colour does: descending gives eight interpolated values, ascending gives six and
/// spends the last two entries on nought and full. A decoder that assumed one of them reads every texel of half
/// the blocks wrong.
///
/// **Each interpolated entry rounded to the nearest byte**, as a device samples it: the format states the mean in
/// exact arithmetic, and `widenChannel` rounds the same way.
void decodeBc3Alpha(std::span<const std::byte, 8> block, BlockAlpha& into);
} // namespace Pixels
