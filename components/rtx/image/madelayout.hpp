#pragma once

#include <cstddef>
#include <cstdint>
#include <span>

#include "texturedata.hpp"
#include "textureformat.hpp"

namespace Rtx
{
    /// Where a made chain's levels stand in a `width` by `height` file: `mCount` levels from the finest
    /// down, in `mFormat`. A file's chain made again by the host (`ChainPass`), in BC7 or the file's own format,
    /// which a slot describes as it stands and reads nothing of its file for.
    struct MadeLayout
    {
        TextureFormat mFormat{};
        std::uint32_t mWidth = 0;
        std::uint32_t mHeight = 0;
        std::uint32_t mCount = 0;

        /// The first level held: what is read of a chain from a level its reader wants, the finer ones left out.
        std::uint32_t mFirst = 0;

        /// The bytes of the levels held, back to back.
        std::size_t bytes() const;

        /// Where `level` begins in a chain held whole, every level before it laid ahead of it.
        std::size_t offsetOf(std::uint32_t level) const;

        /// Describes every level into `levels`, `mCount` long: each held from the first's offset into `bytes()` of
        /// them, those before it at nought and held nowhere.
        void lay(std::span<MipLevel> levels) const;
    };
}
