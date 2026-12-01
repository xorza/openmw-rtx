#include "madelayout.hpp"

#include <algorithm>
#include <cassert>
#include <limits>

namespace Rtx
{
    std::size_t MadeLayout::offsetOf(const std::uint32_t level) const
    {
        assert(level <= mCount && "an offset past the chain's end");
        const TexelLayout laid = layoutOf(mFormat);
        std::size_t bytes = 0;
        for (std::uint32_t at = 0; at < level; ++at)
            bytes += laid.levelBytes(std::max(mWidth >> at, 1u), std::max(mHeight >> at, 1u));
        return bytes;
    }

    std::size_t MadeLayout::bytes() const
    {
        return offsetOf(mCount) - offsetOf(mFirst);
    }

    void MadeLayout::lay(const std::span<MipLevel> levels) const
    {
        assert(mCount > 0 && "a made chain of no level");
        assert(mFirst < mCount && "a chain held from past its last level");
        assert(mCount <= levelsTo1x1(mWidth, mHeight) && "a level under a texel");
        assert(levels.size() == mCount && "a table of another length than the chain's levels");
        assert(bytes() <= std::numeric_limits<std::uint32_t>::max() && "a level past a 32-bit offset");

        const TexelLayout laid = layoutOf(mFormat);
        std::size_t offset = 0;
        for (std::uint32_t level = 0; level < mCount; ++level)
        {
            const bool held = level >= mFirst;
            levels[level] = MipLevel{ .mOffset = static_cast<std::uint32_t>(held ? offset : 0),
                .mWidth = std::max(mWidth >> level, 1u),
                .mHeight = std::max(mHeight >> level, 1u) };
            if (held)
                offset += laid.levelBytes(levels[level].mWidth, levels[level].mHeight);
        }
    }
}
