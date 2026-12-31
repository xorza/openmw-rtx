#pragma once

#include <chrono>
#include <ratio>

namespace Common {
/// `span` in milliseconds and their fraction, the unit every timed figure in this fork is in.
template <class Rep, class Period>
constexpr double millisecondsOf(const std::chrono::duration<Rep, Period> span) {
    return std::chrono::duration<double, std::milli>(span).count();
}
} // namespace Common
