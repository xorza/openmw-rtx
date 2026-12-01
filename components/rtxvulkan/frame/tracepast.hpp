#pragma once

#include <cstdint>

namespace Rtx
{
    /// Whether a chain keeps what a trace leaves for the next one to read: the denoisers' histories
    /// and the air's.
    ///
    /// A picture keeps none: every picture is traced with its past lost, so one image of each
    /// pair holds everything a trace writes. The world's chain keeps both halves.
    enum class TracePast : std::uint8_t
    {
        Kept,
        Dropped,
    };
}
