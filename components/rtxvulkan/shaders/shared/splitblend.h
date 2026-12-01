#ifndef OPENMW_COMPONENTS_RTXVULKAN_SHADERS_SHARED_SPLITBLEND_H
#define OPENMW_COMPONENTS_RTXVULKAN_SHADERS_SHARED_SPLITBLEND_H

#include <components/rtx/shaders/hosttypes.h>
#include <components/rtx/shaders/portable.h>

// What the split blend needs: a split water pixel's light blended with its split neighbours', after the
// cascade composed the frame. Included verbatim by both sides, for the reason `visibility.h` is.

#ifdef RTX_HOST
namespace Rtx::Shaders
{
#endif

    /// Where `splitblend.comp` binds what it reads and writes in set 0, and how many there are.
    const uint SPLIT_BLEND_BIND_LIGHT = 0;
    const uint SPLIT_BLEND_BIND_COMPOSED = 1;
    const uint SPLIT_BLEND_BIND_MOTION = 2;
    const uint SPLIT_BLEND_BIND_STAGE_RECORD = 3;
    const uint SPLIT_BLEND_BIND_UPSCALE_MASKS = 4;
    const uint SPLIT_BLEND_BIND_TILES = 5;
    const uint SPLIT_BLEND_BINDINGS = 6;

    /// Where `splitblend.comp`'s specialization constant sits: whether it writes
    /// `CHANNEL_UPSCALE_MASKS` (`Rtx::UpscaleMasks`).
    const uint SPLIT_BLEND_SPEC_UPSCALE_MASKS = 0u;
    const uint SPLIT_BLEND_SPEC_COUNT = 1u;

    /// The frame's extent, and its number, which says how its fields lie (`fieldSwapOf`).
    struct SplitBlendConstants
    {
        uint mWidth;
        uint mHeight;
        uint mFrame;
    };

#ifdef RTX_HOST
    static_assert(sizeof(SplitBlendConstants) == 12, "SplitBlendConstants must be scalar-packed on every side");
#endif

#ifdef RTX_HOST
}
#endif

#endif
