#include "framespend.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <format>

namespace Rtx {
namespace {
constexpr std::size_t sShown = 3;

static_assert(sStretches.size() >= sShown);

/// The stretches of `spend` with the `sShown` largest ahead, largest first and a tie in `Timing`'s order.
std::array<Timing, sStretches.size()> rank(const FrameSpend& spend) {
    std::array<Timing, sStretches.size()> stretches = sStretches;
    std::ranges::partial_sort(stretches, stretches.begin() + sShown, [&](const Timing a, const Timing b) {
        return spend.at(a) != spend.at(b) ? spend.at(a) > spend.at(b) : indexOf(a) < indexOf(b);
    });
    return stretches;
}
} // namespace

Timing leadingStretch(const FrameSpend& spend) {
    return rank(spend)[0];
}

std::string describeStretches(const FrameSpend& spend) {
    const std::array<Timing, sStretches.size()> stretches = rank(spend);
    std::string described;
    for (std::size_t at = 0; at < sShown; ++at) {
        described
            += std::format("{}{} {:.1f}", at == 0 ? "" : " ", sTimings.name(stretches[at]), spend.at(stretches[at]));
    }
    return described;
}
} // namespace Rtx
