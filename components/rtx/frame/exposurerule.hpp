#pragma once

#include <variant>

namespace Rtx
{
    /// The scale measured off the frame, as the eye adapts. **A frame with no past, a load, a cut, a new world, is
    /// shown at what it meters outright** (`docs/architecture.md`, "A frame with no past is shown at what it
    /// meters"): the eye a place settles on from its first frame, in the game as in a measured run.
    struct MeasuredExposure
    {
        bool operator==(const MeasuredExposure&) const = default;
    };

    /// A scale stated, which nothing measures.
    struct FixedExposure
    {
        float mScale = 1.0f;

        bool operator==(const FixedExposure&) const = default;
    };

    /// What the frame before ended on, measuring nothing and resetting nothing: the frames a harness
    /// compares with a reference hold the exposure the reference measured, so the two are mapped by
    /// one curve and the scale is derived rather than stated.
    struct HeldExposure
    {
        bool operator==(const HeldExposure&) const = default;
    };

    /// What a frame is scaled by before the display curve: one of the three, so no rule says two of
    /// them at once.
    using ExposureRule = std::variant<MeasuredExposure, FixedExposure, HeldExposure>;
}
