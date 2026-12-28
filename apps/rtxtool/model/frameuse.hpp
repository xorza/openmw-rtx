#pragma once

#include <cstdint>

namespace RtxTool
{
    /// What a command draws its frames for.
    enum class FrameUse : std::uint8_t
    {
        /// To look at, as a picture, a digest or a claim about a still: the reference's light, summed.
        Looked,

        /// To be a film: the frames a player sees, and no figure of how long they took, since each is read back and
        /// written.
        Filmed,

        /// To be timed: the frames a player sees, whose figures are the run's.
        Timed,
    };
}
