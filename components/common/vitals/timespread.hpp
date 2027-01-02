#pragma once

#include <algorithm>
#include <array>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace Common {
/// **How many times fell into each of sixteen steps to a doubling**, as HdrHistogram keeps them: a share is read at
/// most 6.25% high, and a thread adds one with no lock. Under a microsecond all are one, and so are those past a
/// minute.
class TimeSpread {
public:
    static constexpr std::size_t sStepsToADoubling = 16;
    static constexpr std::size_t sLeastPower = 10;
    static constexpr std::size_t sMostPower = 36;
    static constexpr std::size_t sSteps = (sMostPower - sLeastPower) * sStepsToADoubling;

    static constexpr std::size_t stepOf(const std::chrono::nanoseconds took) {
        constexpr std::int64_t least = std::int64_t{ 1 } << sLeastPower;
        constexpr std::int64_t most = (std::int64_t{ 1 } << sMostPower) - 1;
        const auto held = static_cast<std::uint64_t>(std::clamp<std::int64_t>(took.count(), least, most));
        const auto power = static_cast<std::size_t>(std::bit_width(held)) - 1;
        return (power - sLeastPower) * sStepsToADoubling + (held >> (power - 4)) % sStepsToADoubling;
    }

    /// Where `step` ends, which none of its times reaches.
    static constexpr std::chrono::nanoseconds endOf(const std::size_t step) {
        const std::size_t power = sLeastPower + step / sStepsToADoubling;
        return std::chrono::nanoseconds((sStepsToADoubling + step % sStepsToADoubling + 1) << (power - 4));
    }

    /// The end of the step that `share` of the times lie in or under, and nought where there are none. None is over
    /// `longest`, which no time was over, as a step ends past the times in it.
    std::chrono::nanoseconds atShare(const double share, const std::chrono::nanoseconds longest) const {
        std::uint64_t all = 0;
        for (const std::uint32_t count : mCounts) {
            all += count;
        }
        const auto wanted = static_cast<std::uint64_t>(std::ceil(share * static_cast<double>(all)));
        std::uint64_t under = 0;
        for (std::size_t step = 0; step < sSteps; ++step) {
            under += mCounts[step];
            if (under > 0 && under >= wanted) {
                return std::min(endOf(step), longest);
            }
        }
        return {};
    }

    std::array<std::uint32_t, sSteps> mCounts{};
};
} // namespace Common
