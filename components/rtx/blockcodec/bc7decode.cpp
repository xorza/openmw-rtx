#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>
#include <tuple>
#include <utility>

#include <smmintrin.h>

#include "bc7.hpp"
#include "bc7format.hpp"
#include "blocktexels.hpp"
#include "vectors.hpp"

namespace Rtx {
namespace {
/// A colour's four channels, sixteen bits each and red the lowest, so that one multiplication weighs all four.
using Lanes = std::uint64_t;
constexpr Lanes sEachLane = 0x0001000100010001;
constexpr Lanes sByteOfEachLane = sEachLane * 0xFF;
constexpr Lanes sAlphaLane = 0xFFFF000000000000;

/// A block's fields from its first bit on. Where each stands is known when a mode is compiled, so a read is a shift.
class BitReader {
public:
    explicit BitReader(const std::span<const std::byte, 16> block) { std::memcpy(mWords.data(), block.data(), 16); }

    /// The next `count` bits, fewer than 64 of them.
    std::uint64_t take(const std::uint32_t count) {
        const std::uint32_t word = mAt / 64;
        const std::uint32_t shift = mAt % 64;
        std::uint64_t bits = mWords[word] >> shift;
        if (shift + count > 64) {
            bits |= mWords[word + 1] << (64 - shift);
        }
        mAt += count;
        return bits & ((std::uint64_t{ 1 } << count) - 1);
    }

private:
    std::array<std::uint64_t, 2> mWords{};
    std::uint32_t mAt = 0;
};

/// `value`'s channels from `bits` bits to eight, the highest bits again below the lowest.
constexpr Lanes widened(const Lanes value, const std::uint32_t bits) {
    return ((value << (8 - bits)) | (value >> (2 * bits - 8))) & sByteOfEachLane;
}

/// `indices` with the bit the anchor `texel` leaves out put back as nought.
constexpr std::uint64_t withAnchor(const std::uint64_t indices, const std::uint32_t texel, const std::uint32_t bits) {
    const std::uint64_t below = (std::uint64_t{ 1 } << (texel * bits + bits - 1)) - 1;
    return (indices & below) | ((indices & ~below) << 1);
}

template <std::uint32_t Bits>
constexpr const auto& weightsOf() {
    if constexpr (Bits == 2) {
        return Bc7::sWeights2;
    } else if constexpr (Bits == 3) {
        return Bc7::sWeights3;
    } else {
        return Bc7::sWeights4;
    }
}

/// An index's weights for the two ends as `_mm_maddubs_epi16` takes them, eight bytes an index: `64 - w, w` a channel.
template <std::uint32_t Bits>
constexpr std::array<std::int8_t, (8u << Bits)> weightPairsOf() {
    std::array<std::int8_t, (8u << Bits)> pairs{};
    for (std::size_t at = 0; at < pairs.size(); ++at) {
        const std::int32_t weight = weightsOf<Bits>()[at / 8];
        pairs[at] = static_cast<std::int8_t>(at % 2 == 0 ? 64 - weight : weight);
    }
    return pairs;
}

/// Every colour an index of `Bits` bits names between two ends, as RGBA8 with red the lowest byte:
/// `(first x (64 - w) + second x w + 32) / 64`, four colours at a time.
template <std::uint32_t Bits>
std::array<std::uint32_t, (1u << Bits)> paletteOf(const Lanes first, const Lanes second) {
    static constexpr std::array<std::int8_t, (8u << Bits)> sPairs = weightPairsOf<Bits>();

    const __m128i ends = _mm_set1_epi64x(static_cast<std::int64_t>(first | second << 8));
    const __m128i half = _mm_set1_epi16(32);
    const auto twoFrom = [&](std::size_t index) {
        const __m128i weights = Vectors::loadInts(sPairs.data() + index * 8);
        return _mm_srli_epi16(_mm_add_epi16(_mm_maddubs_epi16(ends, weights), half), 6);
    };

    std::array<std::uint32_t, (1u << Bits)> palette{};
    for (std::size_t index = 0; index < palette.size(); index += 4) {
        Vectors::storeInts(palette.data() + index, _mm_packus_epi16(twoFrom(index), twoFrom(index + 2)));
    }
    return palette;
}

template <std::size_t Mode>
void decodeMode(BitReader bits, BlockTexels& into) {
    constexpr Bc7::ModeLayout sMode = Bc7::sModes[Mode];

    std::ignore = bits.take(Mode + 1);
    const std::uint64_t partition = bits.take(sMode.mPartitionBits);
    const std::uint64_t rotation = bits.take(sMode.mRotationBits);
    const bool swapsIndices = bits.take(sMode.mIndexSelectionBits) != 0;

    std::array<Lanes, std::size_t{ sMode.mSubsets } * 2> ends{};
    for (std::uint32_t channel = 0; channel < (sMode.mAlphaBits == 0 ? 3u : 4u); ++channel) {
        for (Lanes& end : ends) {
            end |= bits.take(channel < 3 ? sMode.mColourBits : sMode.mAlphaBits) << (channel * 16);
        }
    }

    constexpr std::uint32_t sParity = sMode.mParity == Bc7::ParityBits::None ? 0 : 1;
    if constexpr (sParity != 0) {
        const std::uint64_t parity = bits.take(Bc7::parityBitsOf(sMode));
        for (std::size_t end = 0; end < ends.size(); ++end) {
            const std::size_t bit = sMode.mParity == Bc7::ParityBits::ForAnEnd ? end : end / 2;
            ends[end] = ends[end] << 1 | (parity >> bit & 1) * sEachLane;
        }
    }
    for (Lanes& end : ends) {
        const Lanes colour = widened(end & ~sAlphaLane, sMode.mColourBits + sParity);
        if constexpr (sMode.mAlphaBits == 0) {
            end = colour | (sAlphaLane & sByteOfEachLane);
        } else {
            end = colour | widened(end & sAlphaLane, sMode.mAlphaBits + sParity);
        }
    }

    // The bits the anchors leave out, from the lowest texel up, as each moves those above it.
    std::uint64_t indices = withAnchor(bits.take(Bc7::firstIndexBitsOf(sMode)), 0, sMode.mIndexBits);
    if constexpr (sMode.mSubsets == 2) {
        indices = withAnchor(indices, Bc7::sAnchors2[partition], sMode.mIndexBits);
    } else if constexpr (sMode.mSubsets == 3) {
        const auto [lower, upper] = std::minmax(Bc7::sAnchors3Second[partition], Bc7::sAnchors3Third[partition]);
        indices = withAnchor(withAnchor(indices, lower, sMode.mIndexBits), upper, sMode.mIndexBits);
    }

    std::array<std::uint32_t, 16> texels{};
    constexpr std::uint64_t sIndexMask = (1u << sMode.mIndexBits) - 1;
    if constexpr (sMode.mSecondIndexBits == 0) {
        std::array<std::array<std::uint32_t, (1u << sMode.mIndexBits)>, sMode.mSubsets> palettes{};
        for (std::size_t subset = 0; subset < palettes.size(); ++subset) {
            palettes[subset] = paletteOf<sMode.mIndexBits>(ends[subset * 2], ends[subset * 2 + 1]);
        }
        for (std::uint32_t texel = 0; texel < 16; ++texel) {
            std::uint32_t subset = 0;
            if constexpr (sMode.mSubsets == 2) {
                subset = Bc7::sPartitions2[partition] >> texel & 1;
            } else if constexpr (sMode.mSubsets == 3) {
                subset = Bc7::sPartitions3[partition] >> (texel * 2) & 3;
            }
            texels[texel] = palettes[subset][indices >> (texel * sMode.mIndexBits) & sIndexMask];
        }
    } else {
        // One subset, its colour and its alpha each on indices of its own.
        const std::uint64_t second = withAnchor(bits.take(Bc7::secondIndexBitsOf(sMode)), 0, sMode.mSecondIndexBits);
        constexpr std::uint64_t sSecondMask = (1u << sMode.mSecondIndexBits) - 1;
        const auto byFirst = paletteOf<sMode.mIndexBits>(ends[0], ends[1]);
        const auto bySecond = paletteOf<sMode.mSecondIndexBits>(ends[0], ends[1]);
        for (std::uint32_t texel = 0; texel < 16; ++texel) {
            std::uint32_t colour = byFirst[indices >> (texel * sMode.mIndexBits) & sIndexMask];
            std::uint32_t alpha = bySecond[second >> (texel * sMode.mSecondIndexBits) & sSecondMask];
            if (swapsIndices) {
                std::swap(colour, alpha);
            }
            texels[texel] = (colour & 0x00FFFFFF) | (alpha & 0xFF000000);
        }
    }

    into = std::bit_cast<BlockTexels>(texels);
    if (rotation != 0) {
        for (std::size_t texel = 0; texel < 16; ++texel) {
            std::swap(into[texel * 4 + 3], into[texel * 4 + rotation - 1]);
        }
    }
}
} // namespace

void decodeBc7(const std::span<const std::byte, 16> block, BlockTexels& into) {
    const BitReader bits(block);
    // A block's mode is the number of noughts before its first one.
    switch (std::countr_zero(std::to_integer<std::uint8_t>(block[0]))) {
        case 0:
            return decodeMode<0>(bits, into);
        case 1:
            return decodeMode<1>(bits, into);
        case 2:
            return decodeMode<2>(bits, into);
        case 3:
            return decodeMode<3>(bits, into);
        case 4:
            return decodeMode<4>(bits, into);
        case 5:
            return decodeMode<5>(bits, into);
        case 6:
            return decodeMode<6>(bits, into);
        case 7:
            return decodeMode<7>(bits, into);
        default:
            into = {};
    }
}
} // namespace Rtx
