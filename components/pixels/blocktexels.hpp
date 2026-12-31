#pragma once

#include <array>
#include <cstdint>

namespace Pixels {
/// Sixteen RGBA8 texels along rows from the top left, which is the order every block format indexes by.
using BlockTexels = std::array<std::uint8_t, 64>;
} // namespace Pixels
