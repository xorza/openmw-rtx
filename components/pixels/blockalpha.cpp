#include "blockalpha.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace Pixels {
void encodeBc2Alpha(const BlockTexels& texels, const std::span<std::byte, 8> into) {
    const auto nibbleOf = [&](std::size_t texel) { return (texels[texel * 4 + 3] * 15u + 127u) / 255u; };
    // The low nibble first.
    for (std::size_t pair = 0; pair < into.size(); ++pair) {
        into[pair] = static_cast<std::byte>(nibbleOf(2 * pair) | nibbleOf(2 * pair + 1) << 4);
    }
}

void encodeBc3Alpha(const BlockTexels& texels, const std::span<std::byte, 8> into) {
    std::int32_t least = 255;
    std::int32_t most = 0;
    for (std::size_t texel = 0; texel < 16; ++texel) {
        least = std::min<std::int32_t>(least, texels[texel * 4 + 3]);
        most = std::max<std::int32_t>(most, texels[texel * 4 + 3]);
    }

    // The greater endpoint first, for the palette of eight. A texel's place in it, from the least up, is how many of
    // the seven midpoints it stands at or over: they are odd fourteenths of the way, and the 4 is for a decoder that
    // floors its sevenths.
    const std::int32_t range = most - least;
    constexpr std::array<std::uint64_t, 8> indexOf{ 1, 7, 6, 5, 4, 3, 2, 0 };
    std::uint64_t indices = 0;
    if (range > 0) {
        for (std::size_t texel = 0; texel < 16; ++texel) {
            const std::int32_t above = (texels[texel * 4 + 3] - least) * 14 + 4;
            std::size_t place = 0;
            for (std::int32_t midpoint = 1; midpoint < 14; midpoint += 2) {
                place += above >= range * midpoint ? 1 : 0;
            }
            indices |= indexOf[place] << (texel * 3);
        }
    }

    into[0] = static_cast<std::byte>(most);
    into[1] = static_cast<std::byte>(least);
    for (std::size_t at = 0; at < 6; ++at) {
        into[2 + at] = static_cast<std::byte>(indices >> (at * 8));
    }
}

void decodeBc2Alpha(const std::span<const std::byte, 8> block, BlockAlpha& into) {
    for (std::size_t texel = 0; texel < into.size(); ++texel) {
        const auto packed = std::to_integer<std::uint32_t>(block[texel / 2]);
        const std::uint32_t nibble = texel % 2 == 0 ? packed & 0x0Fu : packed >> 4;
        into[texel] = static_cast<std::uint8_t>(nibble * 17);
    }
}

void decodeBc3Alpha(const std::span<const std::byte, 8> block, BlockAlpha& into) {
    const auto first = std::to_integer<std::uint32_t>(block[0]);
    const auto second = std::to_integer<std::uint32_t>(block[1]);

    std::array<std::uint8_t, 8> palette{ static_cast<std::uint8_t>(first), static_cast<std::uint8_t>(second) };
    if (first > second) {
        for (std::uint32_t i = 1; i < 7; ++i) {
            palette[i + 1] = static_cast<std::uint8_t>(((7 - i) * first + i * second + 3) / 7);
        }
    } else {
        for (std::uint32_t i = 1; i < 5; ++i) {
            palette[i + 1] = static_cast<std::uint8_t>(((5 - i) * first + i * second + 2) / 5);
        }

        palette[6] = 0;
        palette[7] = 255;
    }

    // Forty-eight bits, little-endian across the six bytes that follow the endpoints.
    std::uint64_t indices = 0;
    for (std::size_t i = 0; i < 6; ++i) {
        indices |= std::to_integer<std::uint64_t>(block[2 + i]) << (i * 8);
    }

    for (std::size_t texel = 0; texel < into.size(); ++texel) {
        into[texel] = palette[(indices >> (texel * 3)) & 0x7u];
    }
}
} // namespace Pixels
