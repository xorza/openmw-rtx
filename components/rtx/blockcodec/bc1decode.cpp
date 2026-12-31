#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

#include "bc1.hpp"
#include "blocktexels.hpp"
#include "colourblock.hpp"

namespace Rtx {
namespace {
/// The nearest byte to a palette entry, which stands on a whole byte, a third of one or a half: the sliver past the
/// half holds a tie to its upper byte whichever side the float fell to.
std::uint8_t nearestByte(const float value) {
    return static_cast<std::uint8_t>(value * 255.0f + 0.5f + 1.0f / 1024.0f);
}
} // namespace

void decodeBc1(const std::span<const std::byte, 8> block, const Bc1Palette palette, BlockTexels& into) {
    const ColourBlock read = ColourBlock::read(block, palette);
    std::array<std::array<std::uint8_t, 4>, 4> colours{};
    for (std::size_t entry = 0; entry < colours.size(); ++entry) {
        const osg::Vec3f& colour = read.mPalette[entry];
        colours[entry] = { nearestByte(colour.x()), nearestByte(colour.y()), nearestByte(colour.z()), 255 };
    }
    if (read.mCutout) {
        colours[3] = {};
    }

    for (std::size_t texel = 0; texel < 16; ++texel) {
        std::ranges::copy(colours[read.indexAt(texel)], into.begin() + static_cast<std::ptrdiff_t>(texel * 4));
    }
}
} // namespace Rtx
