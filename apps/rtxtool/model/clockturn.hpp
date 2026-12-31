#pragma once

#include <cstdint>

namespace RtxTool {
/// The scale `steps` powers of two from `scale`, counted from `own`, the game's own, and held between ×1/8, below which
/// the sky stands still to the eye, and ×1024, at which a day passes in under three seconds. One between two powers
/// steps to the nearer one on the side asked for, so ×1.5 goes to ×2 and comes down to ×1. Both scales above nought,
/// and `steps` not nought.
float steppedScale(float own, float scale, std::int32_t steps);

/// How fast a held key runs the time, in hours of it a second: a frame's worth is under `MWWorld::HourWatch`'s jump
/// at eight frames a second and up, so the picture follows it as it follows a fast clock.
inline constexpr double sHeldHoursPerSecond = 2.0;

/// `hours` since day 0 began, moved by `hoursOn` and then by whole days. Hours back stop at day 0's midnight; days back
/// stop at day 0 and keep the hour.
double turnedHours(double hours, double hoursOn, std::int32_t daysOn);
} // namespace RtxTool
