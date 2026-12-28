#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

#include <components/rtx/common/tableshapes.hpp>

namespace Rtx
{
    /// A fog field as the device takes it: every level end to end, the full one first, two channels a
    /// texel, slice by slice (`fogFieldOffsetAt`).
    using FogField = std::span<const std::uint8_t, sFogFieldBytes>;

    /// The fog's fractal field, drawn into a wrapping volume with a chain of levels under it, so a
    /// sampler reads it instead of eight hashes an octave at every march step. One octave, wrapping on
    /// all three axes; the shader builds the fractal from three scales. Every level is normalised to one
    /// mean and spread, so a coarse step loses the detail and never the amount of air. Made by the build
    /// (`makeFogNoise`) and compiled in, so no start spends the 53 ms it takes.
    extern const std::array<std::uint8_t, sFogFieldBytes> sFogNoise;
}
