#pragma once

#include <cassert>
#include <cstdint>

namespace Rtx
{
    /// `value` rounded up to the next multiple of `alignment`, which need not be a power of two.
    constexpr std::uint64_t alignUp(const std::uint64_t value, const std::uint64_t alignment)
    {
        assert(alignment != 0 && "nothing is a multiple of nought");
        return (value + alignment - 1) / alignment * alignment;
    }
}
