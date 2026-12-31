// The search is bc7enc's, by Rich Geldreich (bc7enc_rdo at b9438627eef73a1157e84201b6fa6eb2ffd6d9f0), and makes its
// blocks to the bit: a sum of floats adds in the order his does. His licence is at the end.
#include <algorithm>
#include <array>
#include <bit>
#include <cassert>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <span>

#include <smmintrin.h>

#include "bc7.hpp"
#include "bc7format.hpp"
#include "bc7tables.hpp"
#include "blocktexels.hpp"
#include "vectors.hpp"

namespace Rtx {
namespace {
/// Registers an array can hold, whose attributes a template argument would lose.
struct Lanes {
    __m128i mLanes;
};

struct Floats {
    __m128 mLanes;
};

/// What luma, the two chromas and alpha weigh: 128, 64, 16 and 32, each times four and the chromas brought to luma's
/// range by [BT.709](https://en.wikipedia.org/wiki/YCbCr#ITU-R_BT.709_conversion).
constexpr std::int32_t sLumaWeight = 512;
constexpr std::int32_t sRedWeight = 103;
constexpr std::int32_t sBlueWeight = 18;
constexpr std::int32_t sAlphaWeight = 128;

/// **A block's error fits 32 bits**, so every sum of errors is kept in them. The most each term can be, though no two
/// texels are that far apart in all of them.
static_assert(
    16ull
        * (510ull * 510 * sLumaWeight + 803ull * 803 * sRedWeight + 947ull * 947 * sBlueWeight
            + 255ull * 255 * sAlphaWeight)
    <= std::numeric_limits<std::uint32_t>::max()
);

__m128i sumOf(const __m128i a, const __m128i b, const __m128i c, const __m128i d) {
    return _mm_add_epi32(_mm_add_epi32(a, b), _mm_add_epi32(c, d));
}

std::uint32_t sumOfLanes(const __m128i lanes) {
    const __m128i halves = _mm_add_epi32(lanes, _mm_srli_si128(lanes, 8));
    return static_cast<std::uint32_t>(_mm_cvtsi128_si32(_mm_add_epi32(halves, _mm_srli_si128(halves, 4))));
}

/// The upper eight bytes at sixteen bits each.
__m128i upperBytes(const __m128i bytes) {
    return _mm_unpackhi_epi8(bytes, _mm_setzero_si128());
}

/// Sixteen values of 32 bits as sixteen bytes.
__m128i asBytes(const std::array<Lanes, 4>& values) {
    return _mm_packus_epi16(
        _mm_packs_epi32(values[0].mLanes, values[1].mLanes), _mm_packs_epi32(values[2].mLanes, values[3].mLanes)
    );
}

/// Ones in the lane of each texel `texels` has a bit for, four texels a register.
std::array<Lanes, 4> lanesOf(const std::uint32_t texels) {
    const __m128i every = _mm_set1_epi32(static_cast<std::int32_t>(texels));
    __m128i bit = _mm_setr_epi32(1, 2, 4, 8);
    std::array<Lanes, 4> lanes{};
    for (Lanes& four : lanes) {
        four.mLanes = _mm_cmpeq_epi32(_mm_and_si128(every, bit), bit);
        bit = _mm_slli_epi32(bit, 4);
    }
    return lanes;
}

/// The channels' sum, red's first and alpha's last.
float sumInOrder(const __m128 channels) {
    const __m128 redGreen = _mm_add_ss(channels, _mm_shuffle_ps(channels, channels, _MM_SHUFFLE(1, 1, 1, 1)));
    const __m128 colour = _mm_add_ss(redGreen, _mm_movehl_ps(channels, channels));
    return _mm_cvtss_f32(_mm_add_ss(colour, _mm_shuffle_ps(channels, channels, _MM_SHUFFLE(3, 3, 3, 3))));
}

/// `vector` as long as one, or as it is where it has no length.
__m128 normalized(const __m128 vector) {
    const float squared = sumInOrder(_mm_mul_ps(vector, vector));
    return squared == 0.0f ? vector : _mm_mul_ps(vector, _mm_set1_ps(1.0f / std::sqrt(squared)));
}

__m128 saturated(const __m128 value) {
    return _mm_min_ps(_mm_max_ps(value, _mm_setzero_ps()), _mm_set1_ps(1.0f));
}

/// `vector` without its alpha.
__m128 colourOf(const __m128 vector) {
    return _mm_blend_ps(vector, _mm_setzero_ps(), 0b1000);
}

/// Four texels as an error weighs them.
template <Bc7Error Error>
struct Seen;

template <>
struct Seen<Bc7Error::EachChannel> {
    __m128i mTexels = _mm_setzero_si128();

    Seen() = default;

    explicit Seen(const __m128i texels)
        : mTexels(texels) {}
};

/// Luma, 109 R + 366 G + 37 B, in 512ths, and how far red and blue stand over it.
template <>
struct Seen<Bc7Error::LumaAndChroma> {
    __m128i mLuma = _mm_setzero_si128();
    __m128i mRed = _mm_setzero_si128();
    __m128i mBlue = _mm_setzero_si128();
    __m128i mAlpha = _mm_setzero_si128();

    Seen() = default;

    explicit Seen(const __m128i texels) {
        const __m128i byte = _mm_set1_epi32(0xFF);
        const __m128i shares = _mm_setr_epi16(109, 366, 37, 0, 109, 366, 37, 0);
        mLuma = _mm_hadd_epi32(
            _mm_madd_epi16(_mm_cvtepu8_epi16(texels), shares), _mm_madd_epi16(upperBytes(texels), shares)
        );
        mRed = _mm_sub_epi32(_mm_slli_epi32(_mm_and_si128(texels, byte), 9), mLuma);
        mBlue = _mm_sub_epi32(_mm_slli_epi32(_mm_and_si128(_mm_srli_epi32(texels, 16), byte), 9), mLuma);
        mAlpha = _mm_srli_epi32(texels, 24);
    }

    /// The texel of one lane in all four.
    Seen spread(const std::size_t lane) const {
        const __m128i bytes = _mm_set1_epi32(static_cast<std::int32_t>(0x03020100 + 0x04040404 * lane));
        Seen every;
        every.mLuma = _mm_shuffle_epi8(mLuma, bytes);
        every.mRed = _mm_shuffle_epi8(mRed, bytes);
        every.mBlue = _mm_shuffle_epi8(mBlue, bytes);
        every.mAlpha = _mm_shuffle_epi8(mAlpha, bytes);
        return every;
    }
};

/// How far each of four texels stands from the other four, squared.
template <bool HasAlpha>
__m128i errorsOf(const Seen<Bc7Error::EachChannel>& a, const Seen<Bc7Error::EachChannel>& b) {
    __m128i away = _mm_or_si128(_mm_subs_epu8(a.mTexels, b.mTexels), _mm_subs_epu8(b.mTexels, a.mTexels));
    if constexpr (!HasAlpha) {
        away = _mm_and_si128(away, _mm_set1_epi32(0x00FFFFFF));
    }
    const __m128i lower = _mm_cvtepu8_epi16(away);
    const __m128i upper = upperBytes(away);
    return _mm_hadd_epi32(_mm_madd_epi16(lower, lower), _mm_madd_epi16(upper, upper));
}

template <bool HasAlpha>
__m128i errorsOf(const Seen<Bc7Error::LumaAndChroma>& a, const Seen<Bc7Error::LumaAndChroma>& b) {
    const auto weighed = [](__m128i away, std::int32_t weight) {
        // Each lane fits sixteen signed bits, whose square needs no slow multiplication.
        const __m128i low = _mm_and_si128(away, _mm_set1_epi32(0xFFFF));
        return _mm_mullo_epi32(_mm_madd_epi16(low, low), _mm_set1_epi32(weight));
    };
    const __m128i luma = weighed(_mm_srai_epi32(_mm_sub_epi32(a.mLuma, b.mLuma), 8), sLumaWeight);
    const __m128i red = weighed(_mm_srai_epi32(_mm_sub_epi32(a.mRed, b.mRed), 8), sRedWeight);
    const __m128i blue = weighed(_mm_srai_epi32(_mm_sub_epi32(a.mBlue, b.mBlue), 8), sBlueWeight);
    __m128i alpha = _mm_setzero_si128();
    if constexpr (HasAlpha) {
        alpha = weighed(_mm_sub_epi32(a.mAlpha, b.mAlpha), sAlphaWeight);
    }
    return sumOf(luma, red, blue, alpha);
}

/// The texels one line of colours is searched for: a block's, or those of one subset.
template <Bc7Error Error>
struct Cell {
    /// In the block's order, and past the last the first again, which moves no least or greatest.
    std::array<std::uint32_t, 16> mTexels{};
    std::array<std::uint8_t, 16> mPlaces{};
    std::uint32_t mCount = 0;
    std::array<Lanes, 4> mIsTexel{};

    std::array<Floats, 16> mColours{};
    std::array<Seen<Error>, 4> mSeen{};
    /// Of each channel, 32 bits a lane.
    __m128i mLeast = _mm_setzero_si128();
    __m128i mMost = _mm_setzero_si128();

    /// @param members a bit for each of the block's texels the cell takes, at least one.
    Cell(const std::array<std::uint32_t, 16>& block, const std::uint32_t members) {
        for (std::uint32_t left = members; left != 0; left &= left - 1) {
            const std::int32_t place = std::countr_zero(left);
            mTexels[mCount] = block[static_cast<std::size_t>(place)];
            mPlaces[mCount] = static_cast<std::uint8_t>(place);
            ++mCount;
        }
        assert(mCount > 0);
        std::fill(mTexels.begin() + mCount, mTexels.end(), mTexels[0]);
        mIsTexel = lanesOf((1u << mCount) - 1);

        __m128i least = _mm_set1_epi8(-1);
        __m128i most = _mm_setzero_si128();
        for (std::size_t row = 0; row < 4; ++row) {
            const __m128i four = texelsOf(row);
            mSeen[row] = Seen<Error>(four);
            least = _mm_min_epu8(least, four);
            most = _mm_max_epu8(most, four);
            mColours[row * 4].mLanes = _mm_cvtepi32_ps(_mm_cvtepu8_epi32(four));
            mColours[row * 4 + 1].mLanes = _mm_cvtepi32_ps(_mm_cvtepu8_epi32(_mm_srli_si128(four, 4)));
            mColours[row * 4 + 2].mLanes = _mm_cvtepi32_ps(_mm_cvtepu8_epi32(_mm_srli_si128(four, 8)));
            mColours[row * 4 + 3].mLanes = _mm_cvtepi32_ps(_mm_cvtepu8_epi32(_mm_srli_si128(four, 12)));
        }
        least = _mm_min_epu8(least, _mm_srli_si128(least, 8));
        most = _mm_max_epu8(most, _mm_srli_si128(most, 8));
        mLeast = _mm_cvtepu8_epi32(_mm_min_epu8(least, _mm_srli_si128(least, 4)));
        mMost = _mm_cvtepu8_epi32(_mm_max_epu8(most, _mm_srli_si128(most, 4)));
    }

    __m128i texelsOf(const std::size_t row) const { return Vectors::loadInts(mTexels.data() + row * 4); }

    bool isOneColour() const { return _mm_movemask_epi8(_mm_cmpeq_epi32(mLeast, mMost)) == 0xFFFF; }

    bool isOpaque() const { return _mm_extract_epi32(mLeast, 3) == 255; }
};

/// The two ends of a cell's line as a block spells them, 32 bits a channel, and their parity bits: the low end's the
/// first and the high end's the second, or the one both share.
struct Ends {
    __m128i mLow;
    __m128i mHigh;
    std::uint32_t mParity;
};

bool areSame(const Ends& a, const Ends& b) {
    const __m128i same = _mm_and_si128(_mm_cmpeq_epi32(a.mLow, b.mLow), _mm_cmpeq_epi32(a.mHigh, b.mHigh));
    return _mm_movemask_epi8(same) == 0xFFFF && a.mParity == b.mParity;
}

/// Ends, the index each of a cell's texels takes between them, a byte each, and the error those leave.
struct Fit {
    Ends mEnds;
    __m128i mIndices;
    std::uint32_t mError;
};

/// `endByte` of four channels.
template <std::size_t Mode>
__m128i endBytes(const __m128i values, const std::uint32_t parity) {
    constexpr std::int32_t sBits
        = static_cast<std::int32_t>(Bc7::sModes[Mode].mColourBits) + (Bc7::sHasParity<Mode> ? 1 : 0);
    __m128i high = values;
    if constexpr (Bc7::sHasParity<Mode>) {
        high = _mm_or_si128(_mm_slli_epi32(high, 1), _mm_set1_epi32(static_cast<std::int32_t>(parity)));
    }
    high = _mm_slli_epi32(high, 8 - sBits);
    return _mm_or_si128(high, _mm_srli_epi32(high, sBits));
}

/// Two ends as a reader has them, a byte's value in each lane of 32 bits.
struct ReadEnds {
    __m128i mLow;
    __m128i mHigh;
};

template <std::size_t Mode>
ReadEnds readOf(const Ends& ends) {
    const std::uint32_t ofHigh
        = Bc7::sModes[Mode].mParity == Bc7::ParityBits::ForAnEnd ? ends.mParity >> 1 : ends.mParity;
    return { endBytes<Mode>(ends.mLow, ends.mParity & 1), endBytes<Mode>(ends.mHigh, ofHigh) };
}

/// The colours between two ends at the eight indices `weights` holds the pairs of, 16 bits an index: `channel` of them.
__m128i eightBetween(const ReadEnds& ends, const std::size_t channel, const __m128i weights) {
    const __m128i pairs = _mm_or_si128(ends.mLow, _mm_slli_epi32(ends.mHigh, 8));
    const __m128i everywhere = _mm_set1_epi16(static_cast<std::int16_t>(0x0100 + 0x0404 * channel));
    const __m128i both = _mm_maddubs_epi16(_mm_shuffle_epi8(pairs, everywhere), weights);
    return _mm_srli_epi16(_mm_add_epi16(both, _mm_set1_epi16(32)), 6);
}

/// Sixteen values of each channel as sixteen texels.
std::array<Lanes, 4> interleaved(const std::array<Lanes, 4>& channels) {
    const __m128i redGreenLower = _mm_unpacklo_epi8(channels[0].mLanes, channels[1].mLanes);
    const __m128i redGreenUpper = _mm_unpackhi_epi8(channels[0].mLanes, channels[1].mLanes);
    const __m128i blueAlphaLower = _mm_unpacklo_epi8(channels[2].mLanes, channels[3].mLanes);
    const __m128i blueAlphaUpper = _mm_unpackhi_epi8(channels[2].mLanes, channels[3].mLanes);
    return { { { _mm_unpacklo_epi16(redGreenLower, blueAlphaLower) },
        { _mm_unpackhi_epi16(redGreenLower, blueAlphaLower) }, { _mm_unpacklo_epi16(redGreenUpper, blueAlphaUpper) },
        { _mm_unpackhi_epi16(redGreenUpper, blueAlphaUpper) } } };
}

/// The texel each of sixteen indices names, `channels` holding a palette's sixteen values of each channel.
std::array<Lanes, 4> named(const std::array<Lanes, 4>& channels, const __m128i indices) {
    std::array<Lanes, 4> values{};
    for (std::size_t channel = 0; channel < 4; ++channel) {
        values[channel].mLanes = _mm_shuffle_epi8(channels[channel].mLanes, indices);
    }
    return interleaved(values);
}

/// Every colour an index of `Bits` bits names between two ends, a byte an index and a register a channel.
template <std::uint32_t Bits>
std::array<Lanes, 4> paletteOf(const ReadEnds& ends) {
    const __m128i lower = Vectors::loadInts(Bc7::sEndWeights<Bits>.data());
    const __m128i upper = Vectors::loadInts(Bc7::sEndWeights<Bits>.data() + 16);
    std::array<Lanes, 4> palette{};
    for (std::size_t channel = 0; channel < 4; ++channel) {
        palette[channel].mLanes
            = _mm_packus_epi16(eightBetween(ends, channel, lower), eightBetween(ends, channel, upper));
    }
    return palette;
}

/// Each texel's index in luma and chroma: the nearest of every colour, the first of them on a tie, since luma's line
/// is not the colours' own.
template <std::size_t Mode, bool HasAlpha>
Fit fitTexels(const Cell<Bc7Error::LumaAndChroma>& cell, const Ends& ends) {
    constexpr std::uint32_t sBits = Bc7::sModes[Mode].mIndexBits;
    const std::array<Lanes, 4> palette = interleaved(paletteOf<sBits>(readOf<Mode>(ends)));

    std::array<Lanes, 4> nearest{};
    std::array<Lanes, 4> least{};
    least.fill({ _mm_set1_epi32(std::numeric_limits<std::int32_t>::max()) });
    for (std::size_t index = 0; index < (1u << sBits); index += 4) {
        const Seen<Bc7Error::LumaAndChroma> colours(palette[index / 4].mLanes);
        for (std::size_t lane = 0; lane < 4; ++lane) {
            const Seen<Bc7Error::LumaAndChroma> colour = colours.spread(lane);
            const __m128i named = _mm_set1_epi32(static_cast<std::int32_t>(index + lane));
            for (std::size_t row = 0; row < 4; ++row) {
                const __m128i error = errorsOf<HasAlpha>(colour, cell.mSeen[row]);
                const __m128i isNearer = _mm_cmpgt_epi32(least[row].mLanes, error);
                least[row].mLanes = _mm_min_epi32(least[row].mLanes, error);
                nearest[row].mLanes = _mm_blendv_epi8(nearest[row].mLanes, named, isNearer);
            }
        }
    }

    __m128i error = _mm_setzero_si128();
    for (std::size_t row = 0; row < 4; ++row) {
        error = _mm_add_epi32(error, _mm_and_si128(least[row].mLanes, cell.mIsTexel[row].mLanes));
    }
    return { ends, asBytes(nearest), sumOfLanes(error) };
}

/// Each texel's index where every channel weighs alike: by where the texel falls along the line, the colour there or
/// the one below, whichever is the nearer and the upper on a tie.
template <std::size_t Mode, bool HasAlpha>
Fit fitTexels(const Cell<Bc7Error::EachChannel>& cell, const Ends& ends) {
    using Seen = Seen<Bc7Error::EachChannel>;
    constexpr std::uint32_t sBits = Bc7::sModes[Mode].mIndexBits;
    constexpr std::int32_t sColours = 1 << sBits;

    const ReadEnds read = readOf<Mode>(ends);
    const std::array<Lanes, 4> palette = paletteOf<sBits>(read);

    // Two texels a register: a cell with no alpha is measured along three channels.
    const __m128i channels = _mm_setr_epi32(-1, -1, -1, HasAlpha ? -1 : 0);
    const __m128i lowLanes = _mm_and_si128(read.mLow, channels);
    const __m128i acrossLanes = _mm_sub_epi32(_mm_and_si128(read.mHigh, channels), lowLanes);
    const __m128i low = _mm_packs_epi32(lowLanes, lowLanes);
    const __m128i across = _mm_packs_epi32(acrossLanes, acrossLanes);
    const std::uint32_t length = sumOfLanes(_mm_mullo_epi32(acrossLanes, acrossLanes));
    // The sliver keeps two equal ends from dividing by nought, and is lost in any other sum.
    const __m128 scale = _mm_set1_ps(
        static_cast<float>(sColours) / (static_cast<float>(static_cast<std::int32_t>(length)) + .00000125f)
    );

    std::array<Lanes, 4> above{};
    for (std::size_t row = 0; row < 4; ++row) {
        const __m128i texels = cell.texelsOf(row);
        const __m128i along = _mm_hadd_epi32(
            _mm_madd_epi16(_mm_sub_epi16(_mm_cvtepu8_epi16(texels), low), across),
            _mm_madd_epi16(_mm_sub_epi16(upperBytes(texels), low), across)
        );
        const __m128i nearest
            = _mm_cvttps_epi32(_mm_add_ps(_mm_mul_ps(_mm_cvtepi32_ps(along), scale), _mm_set1_ps(.5f)));
        above[row].mLanes = _mm_min_epi32(_mm_max_epi32(nearest, _mm_set1_epi32(1)), _mm_set1_epi32(sColours - 1));
    }
    const __m128i upper = asBytes(above);
    const std::array<Lanes, 4> upperColours = named(palette, upper);
    const std::array<Lanes, 4> lowerColours = named(palette, _mm_sub_epi8(upper, _mm_set1_epi8(1)));

    std::array<Lanes, 4> isLower{};
    __m128i error = _mm_setzero_si128();
    for (std::size_t row = 0; row < 4; ++row) {
        const __m128i toUpper = errorsOf<HasAlpha>(Seen(upperColours[row].mLanes), cell.mSeen[row]);
        const __m128i toLower = errorsOf<HasAlpha>(Seen(lowerColours[row].mLanes), cell.mSeen[row]);
        isLower[row].mLanes = _mm_cmpgt_epi32(toUpper, toLower);
        error = _mm_add_epi32(error, _mm_and_si128(_mm_min_epi32(toUpper, toLower), cell.mIsTexel[row].mLanes));
    }
    // A lane of ones is one less.
    const __m128i oneLess = _mm_packs_epi16(
        _mm_packs_epi32(isLower[0].mLanes, isLower[1].mLanes), _mm_packs_epi32(isLower[2].mLanes, isLower[3].mLanes)
    );
    return { ends, _mm_add_epi8(upper, oneLess), sumOfLanes(error) };
}

/// Two ends before a block's bits round them, each channel over one.
struct Line {
    __m128 mLow;
    __m128 mHigh;
};

/// Each channel of an end to the nearest value `parity` leaves it. Mode 6 rounds by formula and the others by the
/// midpoints of what a reader has, which differ where two values are as near.
template <std::size_t Mode>
__m128i nearestValues(const __m128 end, const std::uint32_t parity) {
    constexpr std::int32_t sMost = (1 << Bc7::sModes[Mode].mColourBits) - 1;
    __m128i values;
    if constexpr (Mode == 6) {
        const __m128 over = _mm_sub_ps(_mm_mul_ps(end, _mm_set1_ps(255.0f)), _mm_set1_ps(static_cast<float>(parity)));
        values = _mm_cvttps_epi32(_mm_add_ps(_mm_mul_ps(over, _mm_set1_ps(.5f)), _mm_set1_ps(.5f)));
    } else {
        const auto& midpoints = Bc7::sMidpoints<Mode>[parity];
        const __m128i cut = _mm_cvttps_epi32(_mm_mul_ps(end, _mm_set1_ps(static_cast<float>(sMost))));
        const __m128 midpoint = _mm_setr_ps(
            midpoints[static_cast<std::size_t>(_mm_cvtsi128_si32(cut))],
            midpoints[static_cast<std::size_t>(_mm_extract_epi32(cut, 1))],
            midpoints[static_cast<std::size_t>(_mm_extract_epi32(cut, 2))],
            midpoints[static_cast<std::size_t>(_mm_extract_epi32(cut, 3))]
        );
        values = _mm_sub_epi32(cut, _mm_castps_si128(_mm_cmpgt_ps(end, midpoint)));
    }
    return _mm_min_epi32(values, _mm_set1_epi32(sMost));
}

/// The ends nearest `line`, with the parity bits that bring them nearest, noughts on a tie.
template <std::size_t Mode, bool HasAlpha>
Ends roundedEnds(const Line& line) {
    constexpr Bc7::ParityBits sParity = Bc7::sModes[Mode].mParity;
    constexpr std::int32_t sMost = (1 << Bc7::sModes[Mode].mColourBits) - 1;

    Ends ends{ nearestValues<Mode>(line.mLow, 0), nearestValues<Mode>(line.mHigh, 0), 0 };
    if constexpr (sParity != Bc7::ParityBits::None) {
        const __m128i lowOdd = nearestValues<Mode>(line.mLow, 1);
        const __m128i highOdd = nearestValues<Mode>(line.mHigh, 1);

        const __m128 most = _mm_set1_ps(255.0f);
        const auto awayOf = [&](__m128i values, std::uint32_t parity, __m128 end) {
            const __m128 read = _mm_cvtepi32_ps(endBytes<Mode>(values, parity));
            const __m128 away = sParity == Bc7::ParityBits::ForASubset ? _mm_sub_ps(_mm_div_ps(read, most), end)
                                                                       : _mm_sub_ps(read, _mm_mul_ps(end, most));
            return _mm_mul_ps(away, away);
        };
        // A row for each parity of the low end and then of the high one, and then a row a channel.
        __m128 red = awayOf(ends.mLow, 0, line.mLow);
        __m128 green = awayOf(lowOdd, 1, line.mLow);
        __m128 blue = awayOf(ends.mHigh, 0, line.mHigh);
        __m128 alpha = awayOf(highOdd, 1, line.mHigh);
        _MM_TRANSPOSE4_PS(red, green, blue, alpha);

        if constexpr (sParity == Bc7::ParityBits::ForASubset) {
            const auto ofBothEnds = [](__m128 away) { return _mm_add_ps(away, _mm_movehl_ps(away, away)); };
            const __m128 away = _mm_add_ps(_mm_add_ps(ofBothEnds(red), ofBothEnds(green)), ofBothEnds(blue));
            if (_mm_comilt_ss(_mm_shuffle_ps(away, away, _MM_SHUFFLE(1, 1, 1, 1)), away) != 0) {
                ends = { lowOdd, highOdd, 1 };
            }
        } else {
            __m128 away = _mm_add_ps(_mm_add_ps(red, green), blue);
            if constexpr (HasAlpha) {
                away = _mm_add_ps(away, alpha);
            }
            const std::int32_t isOdd = _mm_movemask_ps(_mm_cmplt_ps(
                _mm_shuffle_ps(away, away, _MM_SHUFFLE(3, 3, 1, 1)), _mm_shuffle_ps(away, away, _MM_SHUFFLE(2, 2, 0, 0))
            ));
            if ((isOdd & 1) != 0) {
                ends.mLow = lowOdd;
                ends.mParity |= 1;
            }
            if ((isOdd & 4) != 0) {
                ends.mHigh = highOdd;
                ends.mParity |= 2;
            }
        }
    }

    if constexpr (Mode == 1) {
        // A channel both ends round to one value of has no colour between them: where the line had two, the end with
        // the more room moves one over.
        const __m128i isLost = _mm_and_si128(
            _mm_cmpeq_epi32(ends.mLow, ends.mHigh), _mm_castps_si128(_mm_cmpneq_ps(line.mLow, line.mHigh))
        );
        const __m128i isUpper = _mm_cmpgt_epi32(ends.mLow, _mm_set1_epi32(sMost / 2));
        ends.mLow = _mm_add_epi32(ends.mLow, _mm_and_si128(isLost, isUpper));
        ends.mHigh = _mm_sub_epi32(ends.mHigh, _mm_andnot_si128(isUpper, isLost));
    }
    if constexpr (!HasAlpha) {
        ends.mLow = _mm_insert_epi32(ends.mLow, sMost, 3);
        ends.mHigh = _mm_insert_epi32(ends.mHigh, sMost, 3);
    }
    return ends;
}

/// The direction a cell's texels spread along most, or nought where they do not spread.
template <bool HasAlpha, Bc7Error Error>
__m128 axisOf(const Cell<Error>& cell, const __m128 mean) {
    if constexpr (HasAlpha) {
        // Each texel turns the axis so far towards itself, by its length along it.
        __m128 axis = _mm_setzero_ps();
        for (std::size_t texel = 0; texel < cell.mCount; ++texel) {
            const __m128 away = _mm_sub_ps(cell.mColours[texel].mLanes, mean);
            const __m128 towards = normalized(texel == 0 ? away : axis);
            const __m128 red = _mm_mul_ps(
                _mm_mul_ps(away, _mm_shuffle_ps(away, away, _MM_SHUFFLE(0, 0, 0, 0))),
                _mm_shuffle_ps(towards, towards, _MM_SHUFFLE(0, 0, 0, 0))
            );
            const __m128 green = _mm_mul_ps(
                _mm_mul_ps(away, _mm_shuffle_ps(away, away, _MM_SHUFFLE(1, 1, 1, 1))),
                _mm_shuffle_ps(towards, towards, _MM_SHUFFLE(1, 1, 1, 1))
            );
            const __m128 blue = _mm_mul_ps(
                _mm_mul_ps(away, _mm_shuffle_ps(away, away, _MM_SHUFFLE(2, 2, 2, 2))),
                _mm_shuffle_ps(towards, towards, _MM_SHUFFLE(2, 2, 2, 2))
            );
            const __m128 alpha = _mm_mul_ps(
                _mm_mul_ps(away, _mm_shuffle_ps(away, away, _MM_SHUFFLE(3, 3, 3, 3))),
                _mm_shuffle_ps(towards, towards, _MM_SHUFFLE(3, 3, 3, 3))
            );
            axis = _mm_add_ps(axis, _mm_add_ps(_mm_add_ps(_mm_add_ps(red, green), blue), alpha));
        }
        return normalized(axis);
    } else {
        // Three powers of the covariance matrix, whose columns these are.
        __m128 red = _mm_setzero_ps();
        __m128 green = _mm_setzero_ps();
        __m128 blue = _mm_setzero_ps();
        for (std::size_t texel = 0; texel < cell.mCount; ++texel) {
            const __m128 away = colourOf(_mm_sub_ps(cell.mColours[texel].mLanes, mean));
            red = _mm_add_ps(red, _mm_mul_ps(away, _mm_shuffle_ps(away, away, _MM_SHUFFLE(0, 0, 0, 0))));
            green = _mm_add_ps(green, _mm_mul_ps(away, _mm_shuffle_ps(away, away, _MM_SHUFFLE(1, 1, 1, 1))));
            blue = _mm_add_ps(blue, _mm_mul_ps(away, _mm_shuffle_ps(away, away, _MM_SHUFFLE(2, 2, 2, 2))));
        }

        __m128 axis = _mm_setr_ps(.9f, 1.0f, .7f, 0.0f);
        for (std::uint32_t power = 0; power < 3; ++power) {
            axis = _mm_add_ps(
                _mm_add_ps(
                    _mm_mul_ps(_mm_shuffle_ps(axis, axis, _MM_SHUFFLE(0, 0, 0, 0)), red),
                    _mm_mul_ps(_mm_shuffle_ps(axis, axis, _MM_SHUFFLE(1, 1, 1, 1)), green)
                ),
                _mm_mul_ps(_mm_shuffle_ps(axis, axis, _MM_SHUFFLE(2, 2, 2, 2)), blue)
            );
            const __m128 size = _mm_andnot_ps(_mm_set1_ps(-0.0f), axis);
            const __m128 ofTwo = _mm_max_ps(size, _mm_movehl_ps(size, size));
            const float greatest
                = _mm_cvtss_f32(_mm_max_ss(ofTwo, _mm_shuffle_ps(size, size, _MM_SHUFFLE(1, 1, 1, 1))));
            if (greatest > 1e-10f) {
                axis = _mm_mul_ps(axis, _mm_set1_ps(1.0f / greatest));
            }
        }
        const float squared = sumInOrder(_mm_mul_ps(axis, axis));
        return squared < 1e-10f ? _mm_setzero_ps() : _mm_mul_ps(axis, _mm_set1_ps(1.0f / std::sqrt(squared)));
    }
}

/// The mean of a cell's texels, in bytes and over one.
struct Mean {
    __m128 mBytes;
    __m128 mOverOne;

    template <Bc7Error Error>
    explicit Mean(const Cell<Error>& cell) {
        __m128 sum = _mm_setzero_ps();
        for (std::size_t texel = 0; texel < cell.mCount; ++texel) {
            sum = _mm_add_ps(sum, cell.mColours[texel].mLanes);
        }
        const auto count = static_cast<float>(cell.mCount);
        mBytes = _mm_mul_ps(sum, _mm_set1_ps(1.0f / count));
        mOverOne = saturated(_mm_mul_ps(sum, _mm_set1_ps(1.0f / (count * 255.0f))));
    }
};

/// The line through the texels' mean along their axis, as far as they reach.
template <bool HasAlpha, Bc7Error Error>
Line lineAlong(const Cell<Error>& cell, const Mean& mean) {
    __m128 axis = axisOf<HasAlpha>(cell, mean.mBytes);
    if (sumInOrder(_mm_mul_ps(axis, axis)) < .5f) {
        axis = Error == Bc7Error::LumaAndChroma ? _mm_setr_ps(.213f, .715f, .072f, HasAlpha ? .715f : 0.0f)
                                                : _mm_setr_ps(1.0f, 1.0f, 1.0f, HasAlpha ? 1.0f : 0.0f);
        axis = normalized(axis);
    }

    __m128 least = _mm_set1_ps(1e+9f);
    __m128 most = _mm_set1_ps(-1e+9f);
    for (std::size_t texel = 0; texel < cell.mCount; texel += 4) {
        __m128 red = _mm_sub_ps(cell.mColours[texel].mLanes, mean.mBytes);
        __m128 green = _mm_sub_ps(cell.mColours[texel + 1].mLanes, mean.mBytes);
        __m128 blue = _mm_sub_ps(cell.mColours[texel + 2].mLanes, mean.mBytes);
        __m128 alpha = _mm_sub_ps(cell.mColours[texel + 3].mLanes, mean.mBytes);
        _MM_TRANSPOSE4_PS(red, green, blue, alpha);
        const __m128 along = _mm_add_ps(
            _mm_add_ps(
                _mm_add_ps(
                    _mm_mul_ps(red, _mm_shuffle_ps(axis, axis, _MM_SHUFFLE(0, 0, 0, 0))),
                    _mm_mul_ps(green, _mm_shuffle_ps(axis, axis, _MM_SHUFFLE(1, 1, 1, 1)))
                ),
                _mm_mul_ps(blue, _mm_shuffle_ps(axis, axis, _MM_SHUFFLE(2, 2, 2, 2)))
            ),
            _mm_mul_ps(alpha, _mm_shuffle_ps(axis, axis, _MM_SHUFFLE(3, 3, 3, 3)))
        );
        least = _mm_min_ps(least, along);
        most = _mm_max_ps(most, along);
    }
    least = _mm_min_ps(least, _mm_movehl_ps(least, least));
    least = _mm_min_ps(least, _mm_shuffle_ps(least, least, _MM_SHUFFLE(1, 1, 1, 1)));
    most = _mm_max_ps(most, _mm_movehl_ps(most, most));
    most = _mm_max_ps(most, _mm_shuffle_ps(most, most, _MM_SHUFFLE(1, 1, 1, 1)));

    const auto endAt = [&](__m128 along) {
        const __m128 reach = _mm_mul_ss(along, _mm_set_ss(1.0f / 255.0f));
        return saturated(
            _mm_add_ps(mean.mOverOne, _mm_mul_ps(axis, _mm_shuffle_ps(reach, reach, _MM_SHUFFLE(0, 0, 0, 0))))
        );
    };
    const Line line{ endAt(least), endAt(most) };
    return sumInOrder(line.mLow) > sumInOrder(line.mHigh) ? Line{ line.mHigh, line.mLow } : line;
}

/// The two ends, in bytes, that leave the least squared error where each texel keeps its index, by the
/// [normal equations](http://www.cs.cornell.edu/~bindel/class/cs3220-s12/notes/lec10.pdf). The end of the last index
/// comes first, so a line is turned about by each fit.
template <std::uint32_t Bits, Bc7Error Error>
Line fittedLine(const Cell<Error>& cell, const __m128i indices) {
    std::array<std::uint8_t, 16> index{};
    Vectors::storeInts(index.data(), indices);

    __m128 products = _mm_setzero_ps();
    __m128 weighed = _mm_setzero_ps();
    __m128 sum = _mm_setzero_ps();
    for (std::size_t texel = 0; texel < cell.mCount; ++texel) {
        const __m128 weights = _mm_loadu_ps(Bc7::sFitWeights<Bits>[index[texel]].data());
        const __m128 colour = cell.mColours[texel].mLanes;
        products = _mm_add_ps(products, weights);
        weighed = _mm_add_ps(weighed, _mm_mul_ps(_mm_shuffle_ps(weights, weights, _MM_SHUFFLE(3, 3, 3, 3)), colour));
        sum = _mm_add_ps(sum, colour);
    }
    const __m128 rest = _mm_sub_ps(sum, weighed);

    std::array<float, 4> sums{};
    _mm_storeu_ps(sums.data(), products);
    const auto [ofLast, across, ofFirst, unused] = sums;
    const float determinant = ofLast * ofFirst - across * across;
    const float scale = determinant == 0.0f ? determinant : 1.0f / determinant;
    const __m128 mixed = _mm_set1_ps(-across * scale);
    const __m128 last = _mm_add_ps(_mm_mul_ps(_mm_set1_ps(ofFirst * scale), weighed), _mm_mul_ps(mixed, rest));
    const __m128 first = _mm_add_ps(_mm_mul_ps(mixed, weighed), _mm_mul_ps(_mm_set1_ps(ofLast * scale), rest));

    // A channel of one value, which the fit has thrown out of a byte's range, is that value.
    const __m128 isOut = _mm_or_ps(_mm_cmplt_ps(last, _mm_setzero_ps()), _mm_cmpgt_ps(first, _mm_set1_ps(255.0f)));
    const __m128 isLost = _mm_and_ps(isOut, _mm_castsi128_ps(_mm_cmpeq_epi32(cell.mLeast, cell.mMost)));
    const __m128 value = _mm_cvtepi32_ps(cell.mLeast);
    return { _mm_blendv_ps(last, value, isLost), _mm_blendv_ps(first, value, isLost) };
}

/// A cell as the one colour of a line nearest `colour`, 32 bits a channel, every texel at one index.
template <std::size_t Mode, bool HasAlpha, Bc7Error Error>
Fit fitOneColour(const Cell<Error>& cell, const __m128i colour) {
    constexpr std::size_t sChannels = HasAlpha ? 4 : 3;
    constexpr std::uint32_t sIndex = Bc7::sOneColourIndex<Mode>;

    std::array<std::uint32_t, 4> channels{};
    Vectors::storeInts(channels.data(), colour);
    std::uint32_t parity = 0;
    std::uint32_t leastError = std::numeric_limits<std::uint32_t>::max();
    for (std::uint32_t choice = 0; choice < Bc7::sMatches<Mode>.size(); ++choice) {
        std::uint32_t error = 0;
        for (std::size_t channel = 0; channel < sChannels; ++channel) {
            error += Bc7::sMatches<Mode>[choice][channels[channel]].mError;
        }
        if (error < leastError) {
            leastError = error;
            parity = choice;
        }
    }

    const auto& matches = Bc7::sMatches<Mode>[parity];
    std::array<std::uint32_t, 4> low{};
    std::array<std::uint32_t, 4> high{};
    for (std::size_t channel = 0; channel < sChannels; ++channel) {
        low[channel] = matches[channels[channel]].mLow;
        high[channel] = matches[channels[channel]].mHigh;
    }
    const Ends ends{ Vectors::loadInts(low.data()), Vectors::loadInts(high.data()), parity };

    ReadEnds read = readOf<Mode>(ends);
    if constexpr (Mode == 7) {
        // As bc7enc weighs it: without the two bits a reader repeats below an end's six.
        read = { _mm_and_si128(read.mLow, _mm_set1_epi32(0xFC)), _mm_and_si128(read.mHigh, _mm_set1_epi32(0xFC)) };
    }
    const __m128i indices = _mm_set1_epi8(static_cast<char>(sIndex));
    const Seen<Error> every(named(paletteOf<Bc7::sModes[Mode].mIndexBits>(read), indices)[0].mLanes);
    __m128i error = _mm_setzero_si128();
    for (std::size_t row = 0; row < 4; ++row) {
        error = _mm_add_epi32(
            error, _mm_and_si128(errorsOf<HasAlpha>(every, cell.mSeen[row]), cell.mIsTexel[row].mLanes)
        );
    }
    return { ends, indices, sumOfLanes(error) };
}

/// **The nearest line a cell is searched for**: along its texels' axis, then fitted to the indices that gave, and for
/// a subset the nearest one colour to its mean.
template <std::size_t Mode, bool HasAlpha, Bc7Error Error>
Fit fitCell(const Cell<Error>& cell) {
    constexpr bool sIsSubset = Bc7::sModes[Mode].mSubsets == 2;
    if constexpr (sIsSubset) {
        if (cell.isOneColour()) {
            return fitOneColour<Mode, HasAlpha>(cell, cell.mLeast);
        }
    }

    const Mean mean(cell);
    Fit best = fitTexels<Mode, HasAlpha>(cell, roundedEnds<Mode, HasAlpha>(lineAlong<HasAlpha>(cell, mean)));
    if (best.mError == 0) {
        return best;
    }

    const Line fitted = fittedLine<Bc7::sModes[Mode].mIndexBits>(cell, best.mIndices);
    const __m128 overOne = _mm_set1_ps(1.0f / 255.0f);
    const Ends ends = roundedEnds<Mode, HasAlpha>({ saturated(_mm_mul_ps(fitted.mLow, overOne)),
        saturated(_mm_mul_ps(fitted.mHigh, overOne)) });
    if (!areSame(ends, best.mEnds)) {
        const Fit fit = fitTexels<Mode, HasAlpha>(cell, ends);
        if (fit.mError < best.mError) {
            best = fit;
        }
    }

    if constexpr (sIsSubset) {
        if (best.mError != 0) {
            const __m128i colour
                = _mm_cvttps_epi32(_mm_add_ps(_mm_set1_ps(.5f), _mm_mul_ps(mean.mOverOne, _mm_set1_ps(255.0f))));
            const Fit fit = fitOneColour<Mode, HasAlpha>(cell, colour);
            if (fit.mError < best.mError) {
                best = fit;
            }
        }
    }
    return best;
}

/// **What a partition would leave of a block's error**, estimated: each subset's ends the corners of its texels'
/// bounds, and a texel's index the nearest along the diagonal between them. Both subsets and all sixteen texels at
/// once.
template <std::size_t Mode, Bc7Error Error>
std::uint32_t estimatedError(const Cell<Error>& block, const std::uint32_t partition) {
    constexpr bool sHasAlpha = Bc7::sModes[Mode].mAlphaBits != 0;
    constexpr std::uint32_t sBits = Bc7::sModes[Mode].mIndexBits;
    constexpr std::size_t sBetween = (std::size_t{ 1 } << sBits) - 1;

    const std::array<Lanes, 4> isSecond = lanesOf(Bc7::sPartitions2[partition]);

    // The other subset's texels stand at the far end of each bound, and so move none.
    struct Bounds {
        __m128i mLeast = _mm_set1_epi8(-1);
        __m128i mMost = _mm_setzero_si128();
    };

    std::array<Bounds, 2> bounds{};
    for (std::size_t row = 0; row < 4; ++row) {
        const __m128i texels = block.texelsOf(row);
        const __m128i second = isSecond[row].mLanes;
        const __m128i inFirst = _mm_andnot_si128(second, texels);
        const __m128i inSecond = _mm_and_si128(second, texels);
        bounds[0].mLeast = _mm_min_epu8(bounds[0].mLeast, _mm_or_si128(texels, second));
        bounds[0].mMost = _mm_max_epu8(bounds[0].mMost, inFirst);
        bounds[1].mLeast
            = _mm_min_epu8(bounds[1].mLeast, _mm_or_si128(texels, _mm_andnot_si128(second, _mm_set1_epi8(-1))));
        bounds[1].mMost = _mm_max_epu8(bounds[1].mMost, inSecond);
    }

    // Each subset's palette, eight indices of sixteen bits a channel, its diagonal twice, and halfway between each two
    // of its colours along that diagonal.
    const __m128i channels = _mm_setr_epi32(-1, -1, -1, sHasAlpha ? -1 : 0);
    const __m128i weights = Vectors::loadInts(Bc7::sEndWeights<sBits>.data());
    std::array<std::array<Lanes, 4>, 2> palettes{};
    std::array<Lanes, 2> diagonals{};
    std::array<std::array<std::int32_t, 8>, 2> halfways{};
    for (std::size_t subset = 0; subset < 2; ++subset) {
        __m128i least = bounds[subset].mLeast;
        __m128i most = bounds[subset].mMost;
        least = _mm_min_epu8(least, _mm_srli_si128(least, 8));
        most = _mm_max_epu8(most, _mm_srli_si128(most, 8));
        least = _mm_min_epu8(least, _mm_srli_si128(least, 4));
        most = _mm_max_epu8(most, _mm_srli_si128(most, 4));
        const ReadEnds ends{ _mm_and_si128(_mm_cvtepu8_epi32(least), channels),
            _mm_and_si128(_mm_cvtepu8_epi32(most), channels) };

        std::array<Lanes, 4>& palette = palettes[subset];
        for (std::size_t channel = 0; channel < 4; ++channel) {
            palette[channel].mLanes = eightBetween(ends, channel, weights);
        }

        const __m128i across = _mm_sub_epi32(ends.mHigh, ends.mLow);
        const __m128i diagonal = _mm_packs_epi32(across, across);
        diagonals[subset].mLanes = diagonal;
        const __m128i redGreen = _mm_shuffle_epi32(diagonal, _MM_SHUFFLE(0, 0, 0, 0));
        const __m128i blueAlpha = _mm_shuffle_epi32(diagonal, _MM_SHUFFLE(1, 1, 1, 1));
        const __m128i lower = _mm_add_epi32(
            _mm_madd_epi16(_mm_unpacklo_epi16(palette[0].mLanes, palette[1].mLanes), redGreen),
            _mm_madd_epi16(_mm_unpacklo_epi16(palette[2].mLanes, palette[3].mLanes), blueAlpha)
        );
        const __m128i upper = _mm_add_epi32(
            _mm_madd_epi16(_mm_unpackhi_epi16(palette[0].mLanes, palette[1].mLanes), redGreen),
            _mm_madd_epi16(_mm_unpackhi_epi16(palette[2].mLanes, palette[3].mLanes), blueAlpha)
        );
        const auto halfway = [](__m128i along, __m128i next) {
            return _mm_srai_epi32(_mm_add_epi32(_mm_add_epi32(along, next), _mm_set1_epi32(1)), 1);
        };
        Vectors::storeInts(halfways[subset].data(), halfway(lower, _mm_alignr_epi8(upper, lower, 4)));
        Vectors::storeInts(halfways[subset].data() + 4, halfway(upper, _mm_srli_si128(upper, 4)));
    }

    // A texel's index is the last less each halfway it falls short of.
    std::array<Lanes, 4> indices{};
    for (std::size_t row = 0; row < 4; ++row) {
        const __m128i texels = block.texelsOf(row);
        const __m128i second = isSecond[row].mLanes;
        const __m128i lower
            = _mm_blendv_epi8(diagonals[0].mLanes, diagonals[1].mLanes, _mm_unpacklo_epi32(second, second));
        const __m128i upper
            = _mm_blendv_epi8(diagonals[0].mLanes, diagonals[1].mLanes, _mm_unpackhi_epi32(second, second));
        const __m128i along = _mm_hadd_epi32(
            _mm_madd_epi16(_mm_cvtepu8_epi16(texels), lower), _mm_madd_epi16(upperBytes(texels), upper)
        );
        __m128i index = _mm_set1_epi32(static_cast<std::int32_t>(sBetween));
        for (std::size_t step = 0; step < sBetween; ++step) {
            const __m128i halfway
                = _mm_blendv_epi8(_mm_set1_epi32(halfways[0][step]), _mm_set1_epi32(halfways[1][step]), second);
            index = _mm_add_epi32(index, _mm_cmpgt_epi32(halfway, along));
        }
        indices[row].mLanes = index;
    }

    // The two palettes stand in one register, the second's from the eighth index on.
    const __m128i ofSecond = _mm_and_si128(
        _mm_packs_epi16(
            _mm_packs_epi32(isSecond[0].mLanes, isSecond[1].mLanes),
            _mm_packs_epi32(isSecond[2].mLanes, isSecond[3].mLanes)
        ),
        _mm_set1_epi8(8)
    );
    std::array<Lanes, 4> both{};
    for (std::size_t channel = 0; channel < 4; ++channel) {
        both[channel].mLanes = _mm_packus_epi16(palettes[0][channel].mLanes, palettes[1][channel].mLanes);
    }
    const std::array<Lanes, 4> colours = named(both, _mm_or_si128(asBytes(indices), ofSecond));

    __m128i error = _mm_setzero_si128();
    for (std::size_t row = 0; row < 4; ++row) {
        error = _mm_add_epi32(error, errorsOf<sHasAlpha>(Seen<Error>(colours[row].mLanes), block.mSeen[row]));
    }
    return sumOfLanes(error);
}

/// The partition of the least estimated error, of those worth weighing.
template <std::size_t Mode, Bc7Error Error>
std::uint32_t nearestPartition(const Cell<Error>& block) {
    std::uint32_t nearest = 0;
    std::uint32_t leastError = std::numeric_limits<std::uint32_t>::max();
    std::uint32_t key = 0;
    for (std::size_t at = 0; at < Bc7::sTrials.size() && leastError != 0; ++at) {
        if (at == Bc7::sKeyTrials) {
            key = nearest;
        } else if (at == Bc7::sCommonTrials && nearest != Bc7::sCheckerboard) {
            break;
        }
        const Bc7::PartitionTrial& trial = Bc7::sTrials[at];
        if ((trial.mAfter >> key & 1) == 0) {
            continue;
        }
        const std::uint32_t error = estimatedError<Mode>(block, trial.mPartition);
        if (error < leastError) {
            leastError = error;
            nearest = trial.mPartition;
        }
    }
    return nearest;
}

/// What one mode makes of a block, the indices a byte a texel.
template <std::size_t Mode>
struct Found {
    std::uint32_t mPartition = 0;
    std::array<Ends, Bc7::sModes[Mode].mSubsets> mEnds{};
    __m128i mIndices = _mm_setzero_si128();
    /// Of the alpha alone, in the mode where it has indices of its own.
    __m128i mAlphaIndices = _mm_setzero_si128();
    std::uint32_t mError = 0;
};

template <bool HasAlpha, Bc7Error Error>
Found<6> fitMode6(const Cell<Error>& block) {
    const Fit fit = fitCell<6, HasAlpha>(block);
    return { .mEnds = { fit.mEnds }, .mIndices = fit.mIndices, .mError = fit.mError };
}

/// A block's alphas between two of them, each at the nearest of the four.
struct AlphaFit {
    std::int32_t mLow;
    std::int32_t mHigh;
    __m128i mIndices;
    std::uint32_t mError;
};

template <Bc7Error Error>
AlphaFit fitAlphas(const __m128i alphas, const std::int32_t low, const std::int32_t high) {
    __m128i nearest = _mm_setzero_si128();
    __m128i least = _mm_set1_epi8(-1);
    for (std::int32_t index = 0; index < 4; ++index) {
        const std::int32_t weight = Bc7::sWeights2[static_cast<std::size_t>(index)];
        const __m128i alpha = _mm_set1_epi8(static_cast<char>((low * (64 - weight) + high * weight + 32) >> 6));
        const __m128i away = _mm_or_si128(_mm_subs_epu8(alphas, alpha), _mm_subs_epu8(alpha, alphas));
        const __m128i isAsNear = _mm_cmpeq_epi8(_mm_min_epu8(least, away), least);
        nearest = _mm_blendv_epi8(_mm_set1_epi8(static_cast<char>(index)), nearest, isAsNear);
        least = _mm_min_epu8(least, away);
    }
    const __m128i lower = _mm_cvtepu8_epi16(least);
    const __m128i upper = upperBytes(least);
    const std::uint32_t squared = sumOfLanes(_mm_add_epi32(_mm_madd_epi16(lower, lower), _mm_madd_epi16(upper, upper)));
    return { low, high, nearest, squared * (Error == Bc7Error::LumaAndChroma ? std::uint32_t{ sAlphaWeight } : 1u) };
}

/// Mode 5: the colours between two ends of their own, and the alphas between their least and greatest or, where that
/// is nearer, two fitted to the indices those gave.
template <Bc7Error Error>
Found<5> fitMode5(const Cell<Error>& block) {
    const Fit colour = fitCell<5, false>(block);

    std::array<Lanes, 4> alphaLanes{};
    for (std::size_t row = 0; row < 4; ++row) {
        alphaLanes[row].mLanes = _mm_srli_epi32(block.texelsOf(row), 24);
    }
    const __m128i alphas = asBytes(alphaLanes);
    AlphaFit alpha = fitAlphas<Error>(alphas, _mm_extract_epi32(block.mLeast, 3), _mm_extract_epi32(block.mMost, 3));
    if (alpha.mLow != alpha.mHigh) {
        const Line line = fittedLine<Bc7::sModes[5].mSecondIndexBits>(block, alpha.mIndices);
        const auto rounded = [](__m128 end) {
            const __m128 held
                = _mm_min_ps(_mm_max_ps(_mm_add_ps(end, _mm_set1_ps(.5f)), _mm_setzero_ps()), _mm_set1_ps(255.0f));
            return _mm_extract_epi32(_mm_cvttps_epi32(held), 3);
        };
        const auto [low, high] = std::minmax({ rounded(line.mLow), rounded(line.mHigh) });
        if (low != alpha.mLow || high != alpha.mHigh) {
            const AlphaFit fit = fitAlphas<Error>(alphas, low, high);
            if (fit.mError < alpha.mError) {
                alpha = fit;
            }
        }
    }

    const Ends ends{ _mm_insert_epi32(colour.mEnds.mLow, alpha.mLow, 3),
        _mm_insert_epi32(colour.mEnds.mHigh, alpha.mHigh, 3), 0 };
    return { .mEnds = { ends },
        .mIndices = colour.mIndices,
        .mAlphaIndices = alpha.mIndices,
        .mError = colour.mError + alpha.mError };
}

/// Whether a mode's error beats that of one tried before it: as bc7enc weighs them, in a float, where two that round
/// to one are a tie.
bool isNearer(const std::uint32_t error, const std::uint32_t before) {
    return static_cast<float>(error) + .5f < static_cast<float>(before) + .5f;
}

/// Modes 1 and 7: each subset of the likeliest partition between ends of its own. Not finished, though its error says
/// as much, where the first subset's alone is over `before`.
template <std::size_t Mode, Bc7Error Error>
Found<Mode> fitSubsets(const Cell<Error>& block, const std::uint32_t before) {
    constexpr bool sHasAlpha = Bc7::sModes[Mode].mAlphaBits != 0;
    Found<Mode> found;
    found.mPartition = nearestPartition<Mode>(block);

    std::array<std::uint8_t, 16> indices{};
    for (std::size_t subset = 0; subset < 2; ++subset) {
        const std::uint32_t second = Bc7::sPartitions2[found.mPartition];
        const Cell<Error> cell(block.mTexels, subset == 0 ? ~second & 0xFFFF : second);
        const Fit fit = fitCell<Mode, sHasAlpha>(cell);
        found.mEnds[subset] = fit.mEnds;
        found.mError += fit.mError;
        if (isNearer(before, found.mError)) {
            return found;
        }

        std::array<std::uint8_t, 16> ofCell{};
        Vectors::storeInts(ofCell.data(), fit.mIndices);
        for (std::size_t texel = 0; texel < cell.mCount; ++texel) {
            indices[cell.mPlaces[texel]] = ofCell[texel];
        }
    }
    found.mIndices = Vectors::loadInts(indices.data());
    return found;
}

/// A block's fields from its first bit on.
class BitWriter {
public:
    /// `value` in the next `count` bits, fewer than 64 of them.
    void put(const std::uint64_t value, const std::uint32_t count) {
        assert(value >> count == 0);
        assert(mAt + count <= 128);
        const std::uint32_t word = mAt / 64;
        const std::uint32_t shift = mAt % 64;
        mWords[word] |= value << shift;
        if (shift + count > 64) {
            mWords[word + 1] |= value >> (64 - shift);
        }
        mAt += count;
    }

    void writeTo(const std::span<std::byte, 16> into) const {
        assert(mAt == 128);
        std::memcpy(into.data(), mWords.data(), into.size());
    }

private:
    std::array<std::uint64_t, 2> mWords{};
    std::uint32_t mAt = 0;
};

/// `ends` with those channels the other way round.
Ends turned(const Ends& ends, const __m128i channels, const Bc7::ParityBits parity) {
    const __m128i both = _mm_and_si128(_mm_xor_si128(ends.mLow, ends.mHigh), channels);
    return { _mm_xor_si128(ends.mLow, both), _mm_xor_si128(ends.mHigh, both),
        parity == Bc7::ParityBits::ForAnEnd ? ends.mParity >> 1 | (ends.mParity & 1) << 1 : ends.mParity };
}

/// Sixteen indices, those of `turned` counted from the other end and each of `anchors` without its highest bit, which
/// is then nought.
template <std::uint32_t Bits>
void putIndices(
    BitWriter& bits,
    const std::array<std::uint8_t, 16>& indices,
    const std::uint32_t turned,
    const std::uint32_t anchors
) {
    constexpr std::uint64_t sLast = (1u << Bits) - 1;
    std::uint64_t packed = 0;
    std::uint32_t at = 0;
    for (std::uint32_t texel = 0; texel < 16; ++texel) {
        packed |= (indices[texel] ^ sLast * (turned >> texel & 1)) << at;
        at += Bits - (anchors >> texel & 1);
    }
    bits.put(packed, at);
}

template <std::size_t Mode>
void write(const Found<Mode>& found, const std::span<std::byte, 16> into) {
    constexpr Bc7::ModeLayout sMode = Bc7::sModes[Mode];
    constexpr bool sHasAlphaIndices = sMode.mSecondIndexBits != 0;

    std::array<std::uint8_t, 16> indices{};
    Vectors::storeInts(indices.data(), found.mIndices);
    std::array<Ends, sMode.mSubsets> ends = found.mEnds;

    // An anchor's index leaves its highest bit out, so a subset whose anchor stands nearer the high end is turned.
    std::array<std::uint32_t, sMode.mSubsets> members{ 0xFFFF };
    std::uint32_t anchors = 1;
    if constexpr (sMode.mSubsets == 2) {
        const std::uint32_t second = Bc7::sPartitions2[found.mPartition];
        members = { ~second & 0xFFFF, second };
        anchors |= 1u << Bc7::sAnchors2[found.mPartition];
    }
    const __m128i channels = _mm_setr_epi32(-1, -1, -1, sHasAlphaIndices ? 0 : -1);
    std::uint32_t turnedTexels = 0;
    for (std::size_t subset = 0; subset < ends.size(); ++subset) {
        const auto anchor = static_cast<std::size_t>(std::countr_zero(anchors & members[subset]));
        if (indices[anchor] >> (sMode.mIndexBits - 1) != 0) {
            ends[subset] = turned(ends[subset], channels, sMode.mParity);
            turnedTexels |= members[subset];
        }
    }

    std::array<std::uint8_t, 16> alphaIndices{};
    std::uint32_t turnedAlphas = 0;
    if constexpr (sHasAlphaIndices) {
        Vectors::storeInts(alphaIndices.data(), found.mAlphaIndices);
        if (alphaIndices[0] >> (sMode.mSecondIndexBits - 1) != 0) {
            ends[0] = turned(ends[0], _mm_setr_epi32(0, 0, 0, -1), sMode.mParity);
            turnedAlphas = 0xFFFF;
        }
    }

    BitWriter bits;
    bits.put(std::uint64_t{ 1 } << Mode, Mode + 1);
    bits.put(found.mPartition, sMode.mPartitionBits);
    bits.put(0, sMode.mRotationBits + sMode.mIndexSelectionBits);

    std::array<std::array<std::uint32_t, 4>, std::size_t{ sMode.mSubsets } * 2> values{};
    for (std::size_t subset = 0; subset < ends.size(); ++subset) {
        Vectors::storeInts(values[subset * 2].data(), ends[subset].mLow);
        Vectors::storeInts(values[subset * 2 + 1].data(), ends[subset].mHigh);
    }
    for (std::size_t channel = 0; channel < (sMode.mAlphaBits == 0 ? 3u : 4u); ++channel) {
        for (const std::array<std::uint32_t, 4>& end : values) {
            bits.put(end[channel], channel < 3 ? sMode.mColourBits : sMode.mAlphaBits);
        }
    }
    for (const Ends& ofSubset : ends) {
        bits.put(ofSubset.mParity, Bc7::parityBitsOf(sMode) / sMode.mSubsets);
    }

    putIndices<sMode.mIndexBits>(bits, indices, turnedTexels, anchors);
    if constexpr (sHasAlphaIndices) {
        putIndices<sMode.mSecondIndexBits>(bits, alphaIndices, turnedAlphas, 1);
    }
    bits.writeTo(into);
}

/// The nearest of the modes an opaque block may take: one line for the block, or a line for each of two subsets.
template <Bc7Error Error>
void encodeOpaque(const Cell<Error>& block, const std::span<std::byte, 16> into) {
    const Found<6> whole = fitMode6<false>(block);
    if (whole.mError != 0) {
        const Found<1> subsets = fitSubsets<1>(block, whole.mError);
        if (isNearer(subsets.mError, whole.mError)) {
            return write(subsets, into);
        }
    }
    write(whole, into);
}

/// The nearest of the modes a block with an alpha may take: one line through all four channels, one for the colour and
/// one for the alpha, or a line of four channels for each of two subsets.
template <Bc7Error Error>
void encodeWithAlpha(const Cell<Error>& block, const std::span<std::byte, 16> into) {
    const Found<6> whole = fitMode6<true>(block);
    if (whole.mError == 0) {
        return write(whole, into);
    }
    const Found<5> apart = fitMode5(block);
    const bool isApart = isNearer(apart.mError, whole.mError);
    const std::uint32_t before = isApart ? apart.mError : whole.mError;
    if (before != 0) {
        const Found<7> subsets = fitSubsets<7>(block, before);
        if (isNearer(subsets.mError, before)) {
            return write(subsets, into);
        }
    }
    if (isApart) {
        write(apart, into);
    } else {
        write(whole, into);
    }
}

template <Bc7Error Error>
void encodeBy(const BlockTexels& texels, const Bc7Modes modes, const std::span<std::byte, 16> into) {
    const Cell<Error> block(std::bit_cast<std::array<std::uint32_t, 16>>(texels), 0xFFFF);
    switch (modes) {
        case Bc7Modes::Every:
            return block.isOpaque() ? encodeOpaque(block, into) : encodeWithAlpha(block, into);
        case Bc7Modes::Mode5Alone:
            return write(fitMode5(block), into);
        case Bc7Modes::Mode6Alone:
            return write(block.isOpaque() ? fitMode6<false>(block) : fitMode6<true>(block), into);
    }
}
} // namespace

void encodeBc7(
    const BlockTexels& texels,
    const Bc7Modes modes,
    const Bc7Error error,
    const std::span<std::byte, 16> into
) {
    switch (error) {
        case Bc7Error::LumaAndChroma:
            return encodeBy<Bc7Error::LumaAndChroma>(texels, modes, into);
        case Bc7Error::EachChannel:
            return encodeBy<Bc7Error::EachChannel>(texels, modes, into);
    }
}
} // namespace Rtx

/*
------------------------------------------------------------------------------
This software is available under 2 licenses -- choose whichever you prefer.
If you use this software in a product, attribution / credits is requested but not required.
------------------------------------------------------------------------------
ALTERNATIVE A - MIT License
Copyright(c) 2020-2021 Richard Geldreich, Jr.
Permission is hereby granted, free of charge, to any person obtaining a copy of
this software and associated documentation files(the "Software"), to deal in
the Software without restriction, including without limitation the rights to
use, copy, modify, merge, publish, distribute, sublicense, and / or sell copies
of the Software, and to permit persons to whom the Software is furnished to do
so, subject to the following conditions :
The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.
THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT.IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
------------------------------------------------------------------------------
ALTERNATIVE B - Public Domain(www.unlicense.org)
This is free and unencumbered software released into the public domain.
Anyone is free to copy, modify, publish, use, compile, sell, or distribute this
software, either in source code form or as a compiled binary, for any purpose,
commercial or non - commercial, and by any means.
In jurisdictions that recognize copyright laws, the author or authors of this
software dedicate any and all copyright interest in the software to the public
domain.We make this dedication for the benefit of the public at large and to
the detriment of our heirs and successors.We intend this dedication to be an
overt act of relinquishment in perpetuity of all present and future rights to
this software under copyright law.
THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT.IN NO EVENT SHALL THE
AUTHORS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN
ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION
WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.
------------------------------------------------------------------------------
*/
