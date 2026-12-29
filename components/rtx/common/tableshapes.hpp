#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>

#include <components/rtx/shaders/scene.h>

namespace Rtx
{
    /// How many words the blue-noise tile holds: two streams' odd ranks each, exact in sixteen bits and as a float.
    inline constexpr std::size_t sBlueNoiseWords
        = std::size_t{ Shaders::BLUE_NOISE_PIXELS } * (Shaders::RANDOM_STREAMS / 2);

    /// How many texels `level` of the fog's field is a side: the tile halved that many times, and
    /// never below one.
    constexpr std::uint32_t fogFieldSideAt(std::uint32_t level)
    {
        return std::max(Shaders::FOG_FIELD_SIZE >> level, 1u);
    }

    /// Where `level` begins in the field's bytes, two channels a texel and every level before it whole.
    constexpr std::size_t fogFieldOffsetAt(std::uint32_t level)
    {
        std::size_t offset = 0;
        for (std::uint32_t before = 0; before < level; ++before)
            offset += std::size_t{ 2 } * fogFieldSideAt(before) * fogFieldSideAt(before) * fogFieldSideAt(before);
        return offset;
    }

    /// How many bytes the field holds, every level end to end.
    inline constexpr std::size_t sFogFieldBytes = fogFieldOffsetAt(Shaders::FOG_FIELD_LEVELS);
}
