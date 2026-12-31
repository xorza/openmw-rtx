#include "clockturn.hpp"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstdint>

namespace RtxTool {
namespace {
/// The powers of two of the game's own scale that a clock is held between.
constexpr std::int32_t sSlowest = -3;
constexpr std::int32_t sFastest = 10;
} // namespace

float steppedScale(const float own, const float scale, const std::int32_t steps) {
    assert(own > 0.0f);
    assert(scale > 0.0f);
    assert(steps != 0);

    // A scale these steps made is the own one times a power of two, which a division gives back exactly.
    const double times = static_cast<double>(scale) / static_cast<double>(own);
    const std::int32_t below = std::ilogb(times);
    const std::int32_t from = steps > 0 || std::ldexp(1.0, below) == times ? below : below + 1;
    return std::ldexp(own, std::clamp(from + steps, sSlowest, sFastest));
}

double turnedHours(const double hours, const double hoursOn, const std::int32_t daysOn) {
    const double turned = std::max(hours + hoursOn, 0.0);
    const double day = std::floor(turned / 24.0);
    return std::max(day + daysOn, 0.0) * 24.0 + (turned - day * 24.0);
}
} // namespace RtxTool
