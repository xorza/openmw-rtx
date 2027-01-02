#pragma once

#include <chrono>
#include <cstdint>

#include "figure.hpp"

namespace Vitals {
struct Flag;

/// Raises `mFlag` about its figure once that was past the bound for `mFor`, and again only after it came back.
struct Limit {
    enum class Side : std::uint8_t { Over, Under };

    Figure mFigure;
    Side mSide;

    /// Past it is over or under it, never at it.
    double mBound;
    std::chrono::seconds mFor;
    const Flag* mFlag;
};
} // namespace Vitals
