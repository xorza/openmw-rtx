#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include "bc7format.hpp"

/// What the search for a BC7 block looks up, each made by the compiler.
namespace Rtx::Bc7 {
template <std::size_t Mode>
inline constexpr bool sHasParity = sModes[Mode].mParity != ParityBits::None;

/// The byte a reader widens one channel of an end to, its parity bit below it where `Mode` has one.
template <std::size_t Mode>
constexpr std::uint32_t endByte(const std::uint32_t value, const std::uint32_t parity) {
    constexpr std::uint32_t sBits = sModes[Mode].mColourBits + (sHasParity<Mode> ? 1 : 0);
    const std::uint32_t high = (sHasParity<Mode> ? value << 1 | parity : value) << (8 - sBits);
    return high | high >> sBits;
}

/// Halfway from each value of an end's channel to the next, over one, past which a value rounds up: a table a parity
/// bit. One for the last, which nothing between nought and one is past.
template <std::size_t Mode>
constexpr auto midpointsOf() {
    std::array<std::array<float, (std::size_t{ 1 } << sModes[Mode].mColourBits)>, (sHasParity<Mode> ? 2 : 1)>
        midpoints{};
    for (std::uint32_t parity = 0; parity < midpoints.size(); ++parity) {
        auto& ofParity = midpoints[parity];
        for (std::uint32_t value = 0; value + 1 < ofParity.size(); ++value) {
            const float low = static_cast<float>(endByte<Mode>(value, parity)) / 255.0f;
            const float high = static_cast<float>(endByte<Mode>(value + 1, parity)) / 255.0f;
            ofParity[value] = (low + high) / 2.0f;
        }
        ofParity.back() = 1.0f;
    }
    return midpoints;
}

template <std::size_t Mode>
inline constexpr auto sMidpoints = midpointsOf<Mode>();

/// The two ends of one channel whose colour at the index a block of one colour takes comes nearest a byte, and the
/// square of how far off it is.
struct ChannelMatch {
    std::uint8_t mLow = 0;
    std::uint8_t mHigh = 0;
    std::uint16_t mError = 0;
};

/// The index a subset of one colour takes in the modes of two subsets.
template <std::size_t Mode>
inline constexpr std::uint32_t sOneColourIndex = Mode == 1 ? 2 : 1;

/// The match of every byte, a table for each choice of a subset's parity bits: the low end's the choice's first bit and
/// the high end's its second, or the one bit both share. Of equals the first pair in the order of the low end and then
/// the high one.
template <std::size_t Mode>
constexpr auto matchesOf() {
    constexpr bool sShared = sModes[Mode].mParity == ParityBits::ForASubset;
    constexpr std::uint32_t sLevels = 1u << sModes[Mode].mColourBits;
    constexpr std::uint32_t sWeight = weightsOf<sModes[Mode].mIndexBits>()[sOneColourIndex<Mode>];
    constexpr std::uint32_t sNone = sLevels * sLevels;

    std::array<std::array<ChannelMatch, 256>, (sShared ? 2 : 4)> matches{};
    for (std::uint32_t choice = 0; choice < matches.size(); ++choice) {
        // The first pair that reaches each value, so that a byte weighs values and not every pair.
        std::array<std::uint32_t, 256> reached{};
        reached.fill(sNone);
        for (std::uint32_t pair = sNone; pair-- > 0;) {
            const std::uint32_t low = endByte<Mode>(pair / sLevels, choice & 1);
            const std::uint32_t high = endByte<Mode>(pair % sLevels, sShared ? choice : choice >> 1);
            reached[(low * (64 - sWeight) + high * sWeight + 32) >> 6] = pair;
        }

        for (std::uint32_t value = 0; value < 256; ++value) {
            std::uint32_t first = sNone;
            std::uint32_t away = 0;
            for (; first == sNone; ++away) {
                const std::uint32_t under = value >= away ? reached[value - away] : sNone;
                const std::uint32_t over = value + away < 256 ? reached[value + away] : sNone;
                first = under < over ? under : over;
            }
            --away;
            matches[choice][value] = { static_cast<std::uint8_t>(first / sLevels),
                static_cast<std::uint8_t>(first % sLevels), static_cast<std::uint16_t>(away * away) };
        }
    }
    return matches;
}

template <std::size_t Mode>
inline constexpr auto sMatches = matchesOf<Mode>();

/// What an index adds to the normal equations of a least-squares fit, `w` being how far it stands from the first end to
/// the second: `w x w`, `w x (1 - w)`, `(1 - w) x (1 - w)` and `w`. To six decimals, as bc7enc states them, since a fit
/// may stand on the next float over.
template <std::uint32_t Bits>
constexpr auto fitWeightsOf() {
    std::array<std::array<float, 4>, (std::size_t{ 1 } << Bits)> weights{};
    for (std::size_t index = 0; index < weights.size(); ++index) {
        // In parts of 64 x 64, to the nearest millionth.
        const auto toFloat = [](std::uint64_t parts) {
            const std::uint64_t millionths = (parts * 1'000'000 + 2048) / 4096;
            return static_cast<float>(static_cast<double>(millionths) / 1e6);
        };
        const std::uint64_t weight = weightsOf<Bits>()[index];
        weights[index] = { toFloat(weight * weight), toFloat(weight * (64 - weight)),
            toFloat((64 - weight) * (64 - weight)), toFloat(weight * 64) };
    }
    return weights;
}

template <std::uint32_t Bits>
inline constexpr auto sFitWeights = fitWeightsOf<Bits>();

/// The indices' weights as `_mm_maddubs_epi16` takes them, `64 - w, w` an index, and nought past the last.
template <std::uint32_t Bits>
constexpr std::array<std::int8_t, 32> endWeightsOf() {
    std::array<std::int8_t, 32> pairs{};
    for (std::size_t index = 0; index < weightsOf<Bits>().size(); ++index) {
        pairs[index * 2] = static_cast<std::int8_t>(64 - weightsOf<Bits>()[index]);
        pairs[index * 2 + 1] = static_cast<std::int8_t>(weightsOf<Bits>()[index]);
    }
    return pairs;
}

template <std::uint32_t Bits>
inline constexpr std::array<std::int8_t, 32> sEndWeights = endWeightsOf<Bits>();

/// A partition of two subsets and the key partitions it is worth weighing after, a bit each.
struct PartitionTrial {
    std::uint8_t mPartition;
    std::uint32_t mAfter;
};

/// The first trials, the partitions met most, of which the nearest is the key.
inline constexpr std::size_t sKeyTrials = 14;
/// The last partition before those worth weighing only where it is the nearest so far.
inline constexpr std::uint32_t sCheckerboard = 34;
inline constexpr std::size_t sCommonTrials = 35;

/// Geldreich's order, by how often a large set of textures took each partition.
inline constexpr std::array<PartitionTrial, 64> sTrials = [] {
    constexpr std::array<std::uint8_t, 64> sOrder{ 0, 13, 1, 2, 15, 14, 10, 16, 3, 23, 26, 6, 7, 21, 19, 29, 8, 4, 9,
        20, 5, 31, 22, 17, 18, 11, 12, 30, 24, 25, 28, 27, 32, 33, 34, 45, 46, 51, 49, 50, 48, 38, 39, 37, 53, 52, 54,
        36, 57, 58, 55, 41, 40, 42, 43, 59, 44, 56, 47, 35, 60, 63, 62, 61 };
    const auto keys = [](auto... key) { return ((std::uint32_t{ 1 } << key) | ...); };

    std::array<PartitionTrial, 64> trials{};
    for (std::size_t at = 0; at < trials.size(); ++at) {
        trials[at] = { sOrder[at], ~std::uint32_t{ 0 } };
    }
    for (PartitionTrial& trial : trials) {
        switch (trial.mPartition) {
            case 5:
                trial.mAfter = keys(0, 1, 7);
                break;
            case 9:
                trial.mAfter = keys(1, 7, 15);
                break;
            case 12:
                trial.mAfter = keys(7, 13, 15);
                break;
            case 18:
                trial.mAfter = keys(13, 14);
                break;
            case 19:
                trial.mAfter = keys(13, 15, 21);
                break;
            case 20:
                trial.mAfter = keys(13, 16, 23);
                break;
            case 25:
                trial.mAfter = keys(0, 1, 14, 16, 23);
                break;
            case 30:
                trial.mAfter = keys(13, 14, 15, 16);
                break;
            case 33:
                trial.mAfter = keys(0, 1, 2, 3, 23, 26);
                break;
            case 34:
                trial.mAfter = keys(10, 13, 14, 15, 16, 26);
                break;
            default:
                break;
        }
    }
    return trials;
}();
static_assert(sTrials[sCommonTrials - 1].mPartition == sCheckerboard);
} // namespace Rtx::Bc7
