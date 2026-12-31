#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

/// What the search for a BC1 block looks up, each made by the compiler.
///
/// **A block's colours stand on a line from its low end to its high one**, in three steps, or in two where one of the
/// four is a hole. A texel's selector here counts the steps from the low end; how a block spells it is `encodeBc1`'s.
namespace Rtx::Bc1 {
constexpr std::int32_t widened5(const std::int32_t value) {
    return (value << 3) | (value >> 2);
}

constexpr std::int32_t widened6(const std::int32_t value) {
    return (value << 2) | (value >> 4);
}

/// Every value a channel of `Levels` levels has, as a byte.
template <std::size_t Levels>
constexpr std::int32_t widened(const std::size_t level) {
    const auto value = static_cast<std::int32_t>(level);
    return Levels == 32 ? widened5(value) : widened6(value);
}

/// The two ends of one channel whose colour a step from the low one comes nearest a byte, and how far off it is.
struct ChannelMatch {
    std::uint8_t mLow = 0;
    std::uint8_t mHigh = 0;
    std::uint8_t mError = 0;
};

/// The match of every byte. An error is the distance and three hundredths of what lies between the ends, which a
/// card's own interpolation may be off by; so equal ends win a tie, the greatest of them, and else the first pair in
/// the order of the high end and then the low one.
///
/// Made from the value outward: which pair is the best at each colour that a step from the low end reaches, and then
/// for each byte the nearest of those. Every pair weighed against every byte is past the steps a compiler allows a
/// constant.
template <std::size_t Levels, std::int32_t Steps>
constexpr std::array<ChannelMatch, 256> matchesOf() {
    struct Reached {
        std::int32_t mLow = -1;
        std::int32_t mHigh = -1;
        std::int32_t mPenalty = 256;

        constexpr bool isLevel() const { return mLow == mHigh; }
    };

    std::array<Reached, 256> reached{};
    for (std::size_t high = 0; high < Levels; ++high) {
        for (std::size_t low = 0; low < Levels; ++low) {
            const std::int32_t from = widened<Levels>(low);
            const std::int32_t to = widened<Levels>(high);
            const std::int32_t penalty = (from < to ? to - from : from - to) * 3 / 100;
            Reached& best = reached[static_cast<std::size_t>(((Steps - 1) * from + to) / Steps)];
            if (penalty < best.mPenalty || low == high) {
                best = { static_cast<std::int32_t>(low), static_cast<std::int32_t>(high), penalty };
            }
        }
    }

    std::array<ChannelMatch, 256> matches{};
    for (std::int32_t value = 0; value < 256; ++value) {
        Reached best;
        std::int32_t error = 256;
        for (std::int32_t away = 0; away <= error; ++away) {
            for (const std::int32_t at : { value - away, value + away }) {
                if (at < 0 || at > 255 || reached[static_cast<std::size_t>(at)].mLow < 0) {
                    continue;
                }
                const Reached& candidate = reached[static_cast<std::size_t>(at)];
                const std::int32_t candidateError = away + candidate.mPenalty;
                const bool firstOfEquals = candidate.isLevel() ? !best.isLevel() || candidate.mHigh > best.mHigh
                                                               : !best.isLevel()
                        && (candidate.mHigh < best.mHigh
                            || (candidate.mHigh == best.mHigh && candidate.mLow < best.mLow));
                if (candidateError < error || (candidateError == error && firstOfEquals)) {
                    best = candidate;
                    error = candidateError;
                }
            }
        }
        matches[static_cast<std::size_t>(value)] = { static_cast<std::uint8_t>(best.mLow),
            static_cast<std::uint8_t>(best.mHigh), static_cast<std::uint8_t>(error) };
    }
    return matches;
}

template <std::int32_t Steps>
inline constexpr std::array<ChannelMatch, 256> sMatches5 = matchesOf<32, Steps>();
template <std::int32_t Steps>
inline constexpr std::array<ChannelMatch, 256> sMatches6 = matchesOf<64, Steps>();

/// Halfway from each level of a channel to the next, over one, past which a value rounds up; past every value for the
/// last. To six decimals, as rgbcx states them, since a fit may stand on the next float over.
template <std::size_t Levels>
constexpr std::array<float, Levels> midpointsOf() {
    std::array<float, Levels> midpoints{};
    for (std::size_t level = 0; level + 1 < Levels; ++level) {
        const std::int64_t both = widened<Levels>(level) + widened<Levels>(level + 1);
        const std::int64_t millionths = (both * 2'000'000 + 510) / 1020;
        midpoints[level] = static_cast<float>(static_cast<double>(millionths) / 1e6);
    }
    midpoints.back() = 1e+37f;
    return midpoints;
}

inline constexpr std::array<float, 32> sMidpoints5 = midpointsOf<32>();
inline constexpr std::array<float, 64> sMidpoints6 = midpointsOf<64>();

/// **Every way sixteen texels in their order along a line can share out its colours**: so many at the low end, so many
/// a step from it, and so on to the high end, which takes the rest. Numbered by those counts, the low end's the least
/// significant.
template <std::uint32_t Steps>
struct Orderings {
    static constexpr std::size_t sCount = Steps == 3 ? 969 : 153;
    static constexpr std::size_t sKeys = Steps == 3 ? 17 * 17 * 17 : 17 * 17;

    struct Ordering {
        /// The first texel, along the line, of each colour but the low end.
        std::array<std::uint8_t, Steps> mStarts{};

        /// The inverse of the least-squares fit's normal equations, over the bytes' 255: what the ends take of the
        /// texels weighed by their steps from the low end and from the high one. All nought where every texel takes one
        /// colour, which fits no line.
        float mHigh = 0.0f;
        float mAcross = 0.0f;
        float mLow = 0.0f;
    };

    std::array<Ordering, sCount> mOrderings{};
    std::array<std::uint16_t, sKeys> mByCounts{};
};

template <std::uint32_t Steps>
constexpr Orderings<Steps> orderingsOf() {
    Orderings<Steps> orderings;
    std::size_t made = 0;
    for (std::size_t key = 0; key < orderings.sKeys; ++key) {
        std::array<std::uint32_t, Steps + 1> counts{};
        std::uint32_t left = 16;
        std::size_t rest = key;
        bool fits = true;
        for (std::uint32_t step = 0; step < Steps; ++step) {
            counts[step] = static_cast<std::uint32_t>(rest % 17);
            rest /= 17;
            fits = fits && counts[step] <= left;
            left -= fits ? counts[step] : 0;
        }
        if (!fits) {
            continue;
        }
        counts[Steps] = left;

        auto& ordering = orderings.mOrderings[made];
        std::uint32_t start = 0;
        std::uint32_t high = 0;
        std::uint32_t across = 0;
        std::uint32_t low = 0;
        for (std::uint32_t step = 0; step <= Steps; ++step) {
            if (step > 0) {
                ordering.mStarts[step - 1] = static_cast<std::uint8_t>(start);
            }
            start += counts[step];
            high += counts[step] * step * step;
            across += counts[step] * step * (Steps - step);
            low += counts[step] * (Steps - step) * (Steps - step);
        }
        if (const std::uint32_t determinant = high * low - across * across; determinant != 0) {
            const float over = (static_cast<float>(Steps) / 255.0f) / static_cast<float>(determinant);
            ordering.mHigh = static_cast<float>(low) * over;
            ordering.mAcross = -static_cast<float>(across) * over;
            ordering.mLow = static_cast<float>(high) * over;
        }
        orderings.mByCounts[key] = static_cast<std::uint16_t>(made++);
    }
    return orderings;
}

template <std::uint32_t Steps>
inline constexpr Orderings<Steps> sOrderings = orderingsOf<Steps>();
} // namespace Rtx::Bc1
