// The search is rgbcx's at its level 10, by Rich Geldreich (bc7enc_rdo at b9438627eef73a1157e84201b6fa6eb2ffd6d9f0),
// and makes its blocks to the bit; his licence is at the end.
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <span>

#include <smmintrin.h>

#include "bc1.hpp"
#include "bc1orderings.hpp"
#include "bc1tables.hpp"
#include "blocktexels.hpp"
#include "colourblock.hpp"
#include "vectors.hpp"

namespace Rtx {
namespace {
/// The two ends of a line as a block spells them: red, green and blue in 5, 6 and 5 bits from the top.
struct Ends {
    std::uint16_t mLow = 0;
    std::uint16_t mHigh = 0;

    bool operator==(const Ends&) const = default;
};

struct Colour {
    std::int32_t mRed = 0;
    std::int32_t mGreen = 0;
    std::int32_t mBlue = 0;
};

constexpr std::uint16_t spelled(const std::int32_t red, const std::int32_t green, const std::int32_t blue) {
    return static_cast<std::uint16_t>(red << 11 | green << 5 | blue);
}

constexpr Colour widened(const std::uint16_t spelling) {
    return { Bc1::widened5(spelling >> 11), Bc1::widened6(spelling >> 5 & 63), Bc1::widened5(spelling & 31) };
}

/// A colour's channels to the nearest a block can spell.
constexpr std::uint16_t nearestSpelling(const Colour& colour) {
    const auto rounded = [](std::int32_t value, std::int32_t most) {
        const std::int32_t scaled = value * most + 128;
        return (scaled + (scaled >> 8)) >> 8;
    };
    return spelled(rounded(colour.mRed, 31), rounded(colour.mGreen, 63), rounded(colour.mBlue, 31));
}

/// A register an array can hold, whose attributes a template argument would lose.
struct Lanes {
    __m128i mLanes;
};

/// Two texels, sixteen bits a channel, their alpha nought.
using TwoTexels = Lanes;

/// `colour` twice, as `TwoTexels` lays two texels.
__m128i twice(const Colour& colour) {
    return _mm_setr_epi16(
        static_cast<std::int16_t>(colour.mRed), static_cast<std::int16_t>(colour.mGreen),
        static_cast<std::int16_t>(colour.mBlue), 0, static_cast<std::int16_t>(colour.mRed),
        static_cast<std::int16_t>(colour.mGreen), static_cast<std::int16_t>(colour.mBlue), 0
    );
}

/// The three sums of a register of eight sixteen-bit lanes laid as `TwoTexels`, 32 bits a lane.
__m128i sumOfBoth(const __m128i lanes) {
    return _mm_add_epi32(_mm_cvtepu16_epi32(lanes), _mm_cvtepu16_epi32(_mm_srli_si128(lanes, 8)));
}

/// What every search of one block reads of its texels.
struct Block {
    std::array<TwoTexels, 8> mPairs{};
    std::array<std::uint32_t, 16> mColours{};
    __m128i mTotal;
    Colour mMean;
    Colour mLeast;
    Colour mMost;
    bool mGrey;

    explicit Block(const BlockTexels& texels) {
        const __m128i colour = _mm_set1_epi32(0x00FFFFFF);
        const __m128i redEverywhere = _mm_setr_epi8(0, 0, 0, 3, 4, 4, 4, 7, 8, 8, 8, 11, 12, 12, 12, 15);
        __m128i least = colour;
        __m128i most = _mm_setzero_si128();
        __m128i total = _mm_setzero_si128();
        __m128i grey = _mm_set1_epi8(-1);
        for (std::size_t row = 0; row < 4; ++row) {
            const __m128i four = _mm_and_si128(Vectors::loadInts(texels.data() + row * 16), colour);
            Vectors::storeInts(mColours.data() + row * 4, four);
            mPairs[row * 2].mLanes = _mm_cvtepu8_epi16(four);
            mPairs[row * 2 + 1].mLanes = _mm_cvtepu8_epi16(_mm_srli_si128(four, 8));

            least = _mm_min_epu8(least, four);
            most = _mm_max_epu8(most, four);
            total = _mm_add_epi16(total, _mm_add_epi16(mPairs[row * 2].mLanes, mPairs[row * 2 + 1].mLanes));
            grey = _mm_and_si128(grey, _mm_cmpeq_epi8(four, _mm_shuffle_epi8(four, redEverywhere)));
        }
        least = _mm_min_epu8(least, _mm_srli_si128(least, 8));
        most = _mm_max_epu8(most, _mm_srli_si128(most, 8));
        mTotal = sumOfBoth(total);
        mMean = colourOf(_mm_srli_epi32(_mm_add_epi32(mTotal, _mm_set1_epi32(8)), 4));
        mLeast = colourOf(_mm_cvtepu8_epi32(_mm_min_epu8(least, _mm_srli_si128(least, 4))));
        mMost = colourOf(_mm_cvtepu8_epi32(_mm_max_epu8(most, _mm_srli_si128(most, 4))));
        mGrey = _mm_movemask_epi8(grey) == 0xFFFF;
    }

    bool isOneColour() const {
        return mLeast.mRed == mMost.mRed && mLeast.mGreen == mMost.mGreen && mLeast.mBlue == mMost.mBlue;
    }

    Colour at(const std::size_t texel) const {
        const auto channel
            = [&](std::uint32_t place) { return static_cast<std::int32_t>(mColours[texel] >> place & 0xFF); };
        return { channel(0), channel(8), channel(16) };
    }

private:
    static Colour colourOf(const __m128i lanes) {
        return { _mm_cvtsi128_si32(lanes), _mm_extract_epi32(lanes, 1), _mm_extract_epi32(lanes, 2) };
    }
};

/// Two ends, each texel's steps from the low one, and the squared error of the block they make.
struct Fit {
    Ends mEnds;
    __m128i mSteps;
    std::uint32_t mError;
};

/// The squared distances of four texels from four colours, both as pairs.
__m128i squaredDistances(
    const TwoTexels& first,
    const TwoTexels& second,
    const __m128i firstColours,
    const __m128i secondColours
) {
    const __m128i a = _mm_sub_epi16(firstColours, first.mLanes);
    const __m128i b = _mm_sub_epi16(secondColours, second.mLanes);
    return _mm_hadd_epi32(_mm_madd_epi16(a, a), _mm_madd_epi16(b, b));
}

/// Sixteen values of 32 bits as sixteen bytes.
__m128i asBytes(const std::array<Lanes, 4>& values) {
    return _mm_packus_epi16(
        _mm_packs_epi32(values[0].mLanes, values[1].mLanes), _mm_packs_epi32(values[2].mLanes, values[3].mLanes)
    );
}

std::uint32_t sumOfLanes(const __m128i lanes) {
    const __m128i halves = _mm_add_epi32(lanes, _mm_srli_si128(lanes, 8));
    return static_cast<std::uint32_t>(_mm_cvtsi128_si32(_mm_add_epi32(halves, _mm_srli_si128(halves, 4))));
}

/// Each texel's nearest colour of the line between `ends`.
template <std::uint32_t Steps>
Fit fitTexels(const Block& block, Ends ends);

/// Of the four colours, by where a texel falls along the line and the colour below: the nearer of the two, and the one
/// at the step above at a tie, but for the low end, which no card interpolates.
template <>
Fit fitTexels<3>(const Block& block, const Ends ends) {
    const Colour low = widened(ends.mLow);
    const Colour high = widened(ends.mHigh);
    const Colour across{ high.mRed - low.mRed, high.mGreen - low.mGreen, high.mBlue - low.mBlue };
    const std::int32_t length = across.mRed * across.mRed + across.mGreen * across.mGreen + across.mBlue * across.mBlue;

    const auto colourAt = [&](std::int32_t step) {
        const auto channel = [&](std::int32_t from, std::int32_t to) { return ((3 - step) * from + step * to) / 3; };
        return channel(low.mRed, high.mRed) | channel(low.mGreen, high.mGreen) << 8
            | channel(low.mBlue, high.mBlue) << 16;
    };
    const __m128i palette = _mm_setr_epi32(colourAt(0), colourAt(1), colourAt(2), colourAt(3));
    const __m128i from = twice(low);
    const __m128i axis = twice(across);
    // The sliver keeps two equal ends from dividing by nought, and is lost in any other sum.
    const __m128 scale = _mm_set1_ps(4.0f / (static_cast<float>(length) + .00000125f));
    const __m128 half = _mm_set1_ps(0.5f);
    const __m128i one = _mm_set1_epi32(1);
    const __m128i three = _mm_set1_epi32(3);
    const __m128i everyByte = _mm_setr_epi8(0, 0, 0, 0, 4, 4, 4, 4, 8, 8, 8, 8, 12, 12, 12, 12);
    const __m128i channels = _mm_set1_epi32(0x03020100);

    std::array<Lanes, 4> steps{};
    __m128i error = _mm_setzero_si128();
    for (std::size_t row = 0; row < 4; ++row) {
        const TwoTexels& first = block.mPairs[row * 2];
        const TwoTexels& second = block.mPairs[row * 2 + 1];
        const __m128i along = _mm_hadd_epi32(
            _mm_madd_epi16(_mm_sub_epi16(first.mLanes, from), axis),
            _mm_madd_epi16(_mm_sub_epi16(second.mLanes, from), axis)
        );
        const __m128i nearest = _mm_cvttps_epi32(_mm_add_ps(_mm_mul_ps(_mm_cvtepi32_ps(along), scale), half));
        const __m128i above = _mm_min_epi32(_mm_max_epi32(nearest, one), three);
        const __m128i below = _mm_sub_epi32(above, one);

        const __m128i place = _mm_add_epi8(_mm_shuffle_epi8(_mm_slli_epi32(above, 2), everyByte), channels);
        const __m128i coloursAbove = _mm_shuffle_epi8(palette, place);
        const __m128i coloursBelow = _mm_shuffle_epi8(palette, _mm_sub_epi8(place, _mm_set1_epi8(4)));
        const __m128i errorAbove = squaredDistances(
            first, second, _mm_cvtepu8_epi16(coloursAbove), _mm_cvtepu8_epi16(_mm_srli_si128(coloursAbove, 8))
        );
        const __m128i errorBelow = squaredDistances(
            first, second, _mm_cvtepu8_epi16(coloursBelow), _mm_cvtepu8_epi16(_mm_srli_si128(coloursBelow, 8))
        );

        const __m128i isBelow = _mm_or_si128(
            _mm_cmplt_epi32(errorBelow, errorAbove),
            _mm_and_si128(_mm_cmpeq_epi32(errorBelow, errorAbove), _mm_cmpeq_epi32(above, one))
        );
        steps[row].mLanes = _mm_add_epi32(above, isBelow);
        error = _mm_add_epi32(error, _mm_min_epi32(errorAbove, errorBelow));
    }
    return { ends, asBytes(steps), sumOfLanes(error) };
}

/// Of the three colours, all three weighed: the low end first, then the high one, then the half between.
template <>
Fit fitTexels<2>(const Block& block, const Ends ends) {
    const Colour low = widened(ends.mLow);
    const Colour high = widened(ends.mHigh);
    const __m128i lowColour = twice(low);
    const __m128i highColour = twice(high);
    const __m128i halfway = _mm_srli_epi16(_mm_add_epi16(lowColour, highColour), 1);

    std::array<Lanes, 4> steps{};
    __m128i error = _mm_setzero_si128();
    for (std::size_t row = 0; row < 4; ++row) {
        const TwoTexels& first = block.mPairs[row * 2];
        const TwoTexels& second = block.mPairs[row * 2 + 1];
        const __m128i toLow = squaredDistances(first, second, lowColour, lowColour);
        const __m128i toHigh = squaredDistances(first, second, highColour, highColour);
        const __m128i toHalfway = squaredDistances(first, second, halfway, halfway);

        const __m128i toEnd = _mm_min_epi32(toLow, toHigh);
        const __m128i end = _mm_and_si128(_mm_cmplt_epi32(toHigh, toLow), _mm_set1_epi32(2));
        steps[row].mLanes = _mm_blendv_epi8(end, _mm_set1_epi32(1), _mm_cmplt_epi32(toHalfway, toEnd));
        error = _mm_add_epi32(error, _mm_min_epi32(toEnd, toHalfway));
    }
    return { ends, asBytes(steps), sumOfLanes(error) };
}

/// The ends whose colour a step from the low one comes nearest `colour`, a channel at a time.
template <std::uint32_t Steps>
Ends matchOf(const Colour& colour) {
    const Bc1::ChannelMatch& red = Bc1::sMatches5<Steps>[static_cast<std::size_t>(colour.mRed)];
    const Bc1::ChannelMatch& green = Bc1::sMatches6<Steps>[static_cast<std::size_t>(colour.mGreen)];
    const Bc1::ChannelMatch& blue = Bc1::sMatches5<Steps>[static_cast<std::size_t>(colour.mBlue)];
    return { spelled(red.mLow, green.mLow, blue.mLow), spelled(red.mHigh, green.mHigh, blue.mHigh) };
}

template <std::uint32_t Steps>
std::uint32_t matchErrorOf(const Colour& colour) {
    return std::uint32_t{ Bc1::sMatches5<Steps>[static_cast<std::size_t>(colour.mRed)].mError }
    + Bc1::sMatches6<Steps>[static_cast<std::size_t>(colour.mGreen)].mError
        + Bc1::sMatches5<Steps>[static_cast<std::size_t>(colour.mBlue)].mError;
}

/// An end's channels, over one, to 5, 6 and 5 bits: cut off, held to their range, and one more past the midpoint.
__m128i rounded565(const __m128 end) {
    const __m128i most = _mm_setr_epi32(31, 63, 31, 0);
    __m128i cut = _mm_cvttps_epi32(_mm_mul_ps(end, _mm_setr_ps(31.0f, 63.0f, 31.0f, 0.0f)));
    cut = _mm_min_epi32(_mm_max_epi32(cut, _mm_setzero_si128()), most);
    const __m128 midpoint = _mm_setr_ps(
        Bc1::sMidpoints5[static_cast<std::size_t>(_mm_cvtsi128_si32(cut))],
        Bc1::sMidpoints6[static_cast<std::size_t>(_mm_extract_epi32(cut, 1))],
        Bc1::sMidpoints5[static_cast<std::size_t>(_mm_extract_epi32(cut, 2))], 0.0f
    );
    return _mm_and_si128(_mm_sub_epi32(cut, _mm_castps_si128(_mm_cmpgt_ps(end, midpoint))), most);
}

/// The ends that fit the texels best where each takes its step, in least squares.
///
/// @param byLow  the texels' sum, each times its steps from the high end.
/// @param byHigh the same, by the steps from the low end.
template <class Ordering>
Ends fitEnds(const __m128i byLow, const __m128i byHigh, const Ordering& ordering) {
    const __m128 lowSum = _mm_cvtepi32_ps(byLow);
    const __m128 highSum = _mm_cvtepi32_ps(byHigh);
    const __m128 across = _mm_set1_ps(ordering.mAcross);
    const __m128 high = _mm_add_ps(_mm_mul_ps(_mm_set1_ps(ordering.mHigh), highSum), _mm_mul_ps(across, lowSum));
    const __m128 low = _mm_add_ps(_mm_mul_ps(across, highSum), _mm_mul_ps(_mm_set1_ps(ordering.mLow), lowSum));

    const __m128i place = _mm_setr_epi16(1 << 11, 1 << 5, 1, 0, 1 << 11, 1 << 5, 1, 0);
    const __m128i halves = _mm_madd_epi16(_mm_packs_epi32(rounded565(low), rounded565(high)), place);
    const __m128i both = _mm_hadd_epi32(halves, halves);
    return { static_cast<std::uint16_t>(_mm_cvtsi128_si32(both)),
        static_cast<std::uint16_t>(_mm_extract_epi32(both, 1)) };
}

/// `sum` times the line's steps.
template <std::uint32_t Steps>
__m128i timesSteps(const __m128i sum) {
    const __m128i doubled = _mm_slli_epi32(sum, 1);
    return Steps == 3 ? _mm_add_epi32(doubled, sum) : doubled;
}

/// Which ordering shares the texels out as `steps` does.
template <std::uint32_t Steps>
std::size_t orderingOf(const __m128i steps) {
    std::size_t key = 0;
    std::size_t place = 1;
    for (std::uint32_t step = 0; step < Steps; ++step) {
        const __m128i taken = _mm_cmpeq_epi8(steps, _mm_set1_epi8(static_cast<char>(step)));
        key += place * static_cast<std::size_t>(std::popcount(static_cast<std::uint32_t>(_mm_movemask_epi8(taken))));
        place *= 17;
    }
    return Bc1::sOrderings<Steps>.mByCounts[key];
}

/// The texels' sum, each times its step.
__m128i weighedBy(const __m128i steps, const Block& block) {
    // The step of the first texel in each of its three channels, then of the second.
    const __m128i ofFirstPair = _mm_setr_epi8(0, -128, 0, -128, 0, -128, 0, -128, 1, -128, 1, -128, 1, -128, 1, -128);
    __m128i sum = _mm_setzero_si128();
    for (std::size_t pair = 0; pair < block.mPairs.size(); ++pair) {
        const __m128i place = _mm_add_epi8(ofFirstPair, _mm_set1_epi8(static_cast<char>(2 * pair)));
        sum = _mm_add_epi16(sum, _mm_mullo_epi16(block.mPairs[pair].mLanes, _mm_shuffle_epi8(steps, place)));
    }
    return sumOfBoth(sum);
}

/// The texels summed in their order along the line between `ends`: the first none of them, the last all sixteen.
std::array<Lanes, 17> sumsAlong(const Block& block, const Ends ends) {
    const Colour low = widened(ends.mLow);
    const Colour high = widened(ends.mHigh);
    const __m128i axis = twice({ high.mRed - low.mRed, high.mGreen - low.mGreen, high.mBlue - low.mBlue });

    // A key is how far along a texel stands, and between equals which comes first in the block.
    std::array<Lanes, 4> keys{};
    __m128i places = _mm_setr_epi32(0, 1, 2, 3);
    for (std::size_t row = 0; row < 4; ++row) {
        const __m128i along = _mm_hadd_epi32(
            _mm_madd_epi16(block.mPairs[row * 2].mLanes, axis), _mm_madd_epi16(block.mPairs[row * 2 + 1].mLanes, axis)
        );
        keys[row].mLanes = _mm_add_epi32(_mm_slli_epi32(along, 4), places);
        places = _mm_add_epi32(places, _mm_set1_epi32(4));
    }
    std::array<std::int32_t, 16> each{};
    for (std::size_t row = 0; row < 4; ++row) {
        Vectors::storeInts(each.data() + row * 4, keys[row].mLanes);
    }

    // No two keys are equal, so a texel's place is how many keys are under its own.
    std::array<std::uint32_t, 16> inOrder{};
    for (std::size_t texel = 0; texel < 16; ++texel) {
        const __m128i key = _mm_set1_epi32(each[texel]);
        const __m128i firstHalf
            = _mm_packs_epi32(_mm_cmpgt_epi32(key, keys[0].mLanes), _mm_cmpgt_epi32(key, keys[1].mLanes));
        const __m128i secondHalf
            = _mm_packs_epi32(_mm_cmpgt_epi32(key, keys[2].mLanes), _mm_cmpgt_epi32(key, keys[3].mLanes));
        const auto under = static_cast<std::uint32_t>(_mm_movemask_epi8(_mm_packs_epi16(firstHalf, secondHalf)));
        inOrder[static_cast<std::size_t>(std::popcount(under))] = block.mColours[texel];
    }

    std::array<Lanes, 17> sums{};
    sums[0].mLanes = _mm_setzero_si128();
    for (std::size_t texel = 0; texel < 16; ++texel) {
        const __m128i colour = _mm_cvtepu8_epi32(_mm_cvtsi32_si128(static_cast<std::int32_t>(inOrder[texel])));
        sums[texel + 1].mLanes = _mm_add_epi32(sums[texel].mLanes, colour);
    }
    return sums;
}

/// How many orderings a search tries after its fit, and which.
template <std::uint32_t Steps>
constexpr std::size_t sTried = Steps == 3 ? 20 : 8;

template <std::uint32_t Steps>
const auto& likelyAfter(const std::size_t ordering) {
    if constexpr (Steps == 3) {
        return Bc1::sLikelyOf4[ordering];
    } else {
        return Bc1::sLikelyOf3[ordering];
    }
}

/// **The best block of one kind from `start`**: its ends fitted to the texels that took each colour, twice while that
/// is nearer, and then to the orderings most often better than the one that came out.
template <std::uint32_t Steps>
Fit searchFrom(const Block& block, const Ends start) {
    const Bc1::Orderings<Steps>& orderings = Bc1::sOrderings<Steps>;
    // Where every texel takes one colour there is no line to fit, and the ends are the block's mean's.
    const Ends flat = matchOf<Steps>(block.mMean);
    const auto isFlat = [](const auto& ordering) { return ordering.mHigh == 0.0f; };

    Fit best = fitTexels<Steps>(block, start);
    for (std::uint32_t pass = 0; pass < 2 && best.mError != 0; ++pass) {
        const auto& ordering = orderings.mOrderings[orderingOf<Steps>(best.mSteps)];
        const __m128i byHigh = weighedBy(best.mSteps, block);
        const __m128i byLow = _mm_sub_epi32(timesSteps<Steps>(block.mTotal), byHigh);
        const Ends ends = isFlat(ordering) ? flat : fitEnds(byLow, byHigh, ordering);
        if (ends == best.mEnds) {
            break;
        }
        const Fit fit = fitTexels<Steps>(block, ends);
        if (fit.mError >= best.mError) {
            break;
        }
        best = fit;
    }
    if (best.mError == 0) {
        return best;
    }

    // **Every ordering's ends are made before any is weighed, and none behind a branch**: whether one comes to ends
    // tried already is what no predictor learns, and most do. So each is held against all of them at once, and kept or
    // not by a count and not a jump. The same ends give the same error, which is not under the best they were not under
    // before, so which are passed over moves no block.
    const std::array<Lanes, 17> sums = sumsAlong(block, best.mEnds);
    const __m128i all = timesSteps<Steps>(sums[16].mLanes);
    const auto& likely = likelyAfter<Steps>(orderingOf<Steps>(best.mSteps));
    std::array<Ends, sTried<Steps>> made;
    static_assert(made.size() % 4 == 0, "ends weighed four at a time, past the last");
    for (std::size_t at = 0; at < made.size(); ++at) {
        const auto& ordering = orderings.mOrderings[likely[at]];
        // A texel's steps from the high end are how many of the starts it stands before.
        __m128i byLow = _mm_setzero_si128();
        for (const std::uint8_t first : ordering.mStarts) {
            byLow = _mm_add_epi32(byLow, sums[first].mLanes);
        }
        const Ends fitted = fitEnds(byLow, _mm_sub_epi32(all, byLow), ordering);
        made[at] = isFlat(ordering) ? flat : fitted;
    }

    std::array<Ends, sTried<Steps>> untried;
    std::size_t kept = 0;
    const __m128i tried = _mm_set1_epi32(std::bit_cast<std::int32_t>(best.mEnds));
    for (std::size_t at = 0; at < made.size(); ++at) {
        const __m128i ends = _mm_set1_epi32(std::bit_cast<std::int32_t>(made[at]));
        const __m128i before = _mm_set1_epi32(static_cast<std::int32_t>(at));
        __m128i met = _mm_cmpeq_epi32(ends, tried);
        __m128i places = _mm_setr_epi32(0, 1, 2, 3);
        for (std::size_t first = 0; first < made.size(); first += 4) {
            const __m128i equal = _mm_cmpeq_epi32(ends, Vectors::loadInts(made.data() + first));
            met = _mm_or_si128(met, _mm_and_si128(_mm_cmpgt_epi32(before, places), equal));
            places = _mm_add_epi32(places, _mm_set1_epi32(4));
        }
        untried[kept] = made[at];
        kept += _mm_testz_si128(met, met) != 0 ? 1 : 0;
    }

    for (const Ends ends : std::span(untried).first(kept)) {
        const Fit fit = fitTexels<Steps>(block, ends);
        if (fit.mError < best.mError) {
            best = fit;
        }
    }
    return best;
}

/// The ends a search starts from: of greys the least and the greatest, and of colours the two texels furthest apart
/// along the axis the block spreads the most over.
Ends startOf(const Block& block) {
    if (block.mGrey) {
        if (block.mMost.mRed - block.mLeast.mRed < 2) {
            const std::uint16_t first = nearestSpelling(block.at(0));
            return { first, first };
        }
        return { nearestSpelling(block.mLeast), nearestSpelling(block.mMost) };
    }

    // The covariance's upper triangle, red with each, green with green and blue, blue with blue.
    std::array<std::int32_t, 6> spread{};
    for (std::size_t texel = 0; texel < 16; ++texel) {
        const Colour colour = block.at(texel);
        const std::int32_t red = colour.mRed - block.mMean.mRed;
        const std::int32_t green = colour.mGreen - block.mMean.mGreen;
        const std::int32_t blue = colour.mBlue - block.mMean.mBlue;
        spread[0] += red * red;
        spread[1] += red * green;
        spread[2] += red * blue;
        spread[3] += green * green;
        spread[4] += green * blue;
        spread[5] += blue * blue;
    }
    std::array<float, 6> covariance{};
    for (std::size_t at = 0; at < covariance.size(); ++at) {
        covariance[at] = static_cast<float>(spread[at]) * (1.0f / 255.0f);
    }

    // Its greatest axis by four turns of the power iteration, from the block's extent.
    auto red = static_cast<float>(block.mMost.mRed - block.mLeast.mRed);
    auto green = static_cast<float>(block.mMost.mGreen - block.mLeast.mGreen);
    auto blue = static_cast<float>(block.mMost.mBlue - block.mLeast.mBlue);
    red = spread[2] < 0 ? -red : red;
    green = spread[4] < 0 ? -green : green;
    for (std::uint32_t turn = 0; turn < 4; ++turn) {
        const float turnedRed = red * covariance[0] + green * covariance[1] + blue * covariance[2];
        const float turnedGreen = red * covariance[1] + green * covariance[3] + blue * covariance[4];
        blue = red * covariance[2] + green * covariance[4] + blue * covariance[5];
        red = turnedRed;
        green = turnedGreen;
    }

    // Luma's weights, for a block with no axis to speak of.
    Colour axis{ 306, 601, 117 };
    if (const float longest = std::max({ std::fabs(red), std::fabs(green), std::fabs(blue) }); longest >= 2.0f) {
        const float scale = 2048.0f / longest;
        axis = { static_cast<std::int32_t>(red * scale), static_cast<std::int32_t>(green * scale),
            static_cast<std::int32_t>(blue * scale) };
    }

    // The first of the least and the last of the greatest.
    std::size_t least = 0;
    std::size_t greatest = 0;
    std::int32_t leastAlong = std::numeric_limits<std::int32_t>::max();
    std::int32_t greatestAlong = std::numeric_limits<std::int32_t>::min();
    for (std::size_t texel = 0; texel < 16; ++texel) {
        const Colour colour = block.at(texel);
        const std::int32_t along = colour.mRed * axis.mRed + colour.mGreen * axis.mGreen + colour.mBlue * axis.mBlue;
        if (along < leastAlong) {
            leastAlong = along;
            least = texel;
        }
        if (along >= greatestAlong) {
            greatestAlong = along;
            greatest = texel;
        }
    }
    return { nearestSpelling(block.at(least)), nearestSpelling(block.at(greatest)) };
}

/// **A block of four colours states its greater end first, and one of three its lesser**, which is how a reader tells
/// them apart: where that swaps the two, every texel's steps count from the other end.
template <std::uint32_t Steps>
void write(const Fit& fit, const std::span<std::byte, 8> into) {
    // How a block spells the steps from the end it states first.
    constexpr std::array<std::uint32_t, 4> sSpelled
        = Steps == 3 ? std::array{ 0u, 2u, 3u, 1u } : std::array{ 0u, 2u, 1u, 3u };

    std::array<std::uint8_t, 16> steps{};
    Vectors::storeInts(steps.data(), fit.mSteps);
    const auto [low, high] = fit.mEnds;
    const bool swaps = Steps == 3 ? low < high : low > high;
    std::uint32_t indices = 0;
    for (std::uint32_t texel = 0; texel < 16; ++texel) {
        indices |= sSpelled[swaps ? Steps - steps[texel] : steps[texel]] << (texel * 2);
    }

    std::array<std::uint16_t, 2> ends{ swaps ? high : low, swaps ? low : high };
    if (Steps == 3 && low == high) {
        // Two equal ends would read as three colours, so one makes way and every texel takes the other.
        indices = low > 0 ? 0 : 0x55555555;
        ends = low > 0 ? std::array<std::uint16_t, 2>{ low, static_cast<std::uint16_t>(low - 1) }
                       : std::array<std::uint16_t, 2>{ 1, 0 };
    }
    std::memcpy(into.data(), ends.data(), 4);
    std::memcpy(into.data() + 4, &indices, 4);
}
} // namespace

void encodeBc1(const BlockTexels& texels, const Bc1Palette palette, const std::span<std::byte, 8> into) {
    const Block block(texels);
    if (block.isOneColour()) {
        const __m128i oneStep = _mm_set1_epi8(1);
        if (palette == Bc1Palette::ThreeOrFour && matchErrorOf<2>(block.mMean) < matchErrorOf<3>(block.mMean)) {
            write<2>({ matchOf<2>(block.mMean), oneStep, 0 }, into);
        } else {
            write<3>({ matchOf<3>(block.mMean), oneStep, 0 }, into);
        }
        return;
    }

    const Ends start = startOf(block);
    const Fit ofFour = searchFrom<3>(block, start);
    if (palette == Bc1Palette::ThreeOrFour && ofFour.mError != 0) {
        if (const Fit ofThree = searchFrom<2>(block, start); ofThree.mError < ofFour.mError) {
            write<2>(ofThree, into);
            return;
        }
    }
    write<3>(ofFour, into);
}
} // namespace Rtx

/*
------------------------------------------------------------------------------
This software is available under 2 licenses -- choose whichever you prefer.
------------------------------------------------------------------------------
ALTERNATIVE A - MIT License
Copyright(c) 2020 Richard Geldreich, Jr.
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
