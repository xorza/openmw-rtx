#ifndef OPENMW_COMPONENTS_RTXVULKAN_SHADERS_SHARED_HDR_H
#define OPENMW_COMPONENTS_RTXVULKAN_SHADERS_SHARED_HDR_H

#include <components/rtx/shaders/colour.h>
#include <components/rtx/shaders/hosttypes.h>
#include <components/rtx/shaders/portable.h>

// `<cstddef>` for the `offsetof` the pinned layouts below are checked with, last because only the
// host has it.
#ifdef RTX_HOST
#include <cstddef>
#endif

// What the two passes over a picture brighter than white are told: the one that writes it for an HDR10
// display, and the one that reads it back as the SDR picture's bytes.

#ifdef RTX_HOST
namespace Rtx::Shaders
{
#endif

    /// Where `hdrencode.comp` and `sdrread.comp` each bind the picture in set 0.
    const uint HDR_ENCODE_BIND_SHOWN = 0;
    const uint HDR_ENCODE_BINDINGS = 1;
    const uint SDR_READ_BIND_PICTURE = 0;
    const uint SDR_READ_BINDINGS = 1;

    /// Threads along each edge of either pass's workgroup.
    const uint HDR_WORKGROUP = 8;

    /// One step of the ten bits a channel an HDR10 image holds: how far its dither reaches either way.
    const float HDR_DITHER_STEP = 1.0f / 1023.0f;

    struct HdrEncodeConstants
    {
        /// The blue-noise tile the dither draws from.
        uint64 mBlueNoise;

        uint mWidth;
        uint mHeight;

        /// Where white is written, as a share of `PQ_PEAK_NITS`.
        float mWhite;

        /// The brightest the display shows over white, which the interface's glows, added over a bright picture,
        /// can pass.
        float mHeadroom;

        /// What turns the dither from one present to the next.
        uint mFrame;
    };

    struct SdrReadConstants
    {
        /// One word a pixel, four bytes as an SDR picture's texel holds them, row by row.
        uint64 mInto;

        uint mWidth;
        uint mHeight;

        /// `sdrHeadroomOf` the headroom the picture was made at.
        float mHeadroom;

        /// `ToneConstants::mInverseGamma` the picture was made with.
        float mInverseGamma;
    };

#ifdef RTX_HOST
    static_assert(offsetof(HdrEncodeConstants, mFrame) + sizeof(uint) == 28,
        "HdrEncodeConstants must be scalar-packed on every side");
    static_assert(sizeof(SdrReadConstants) == 24, "SdrReadConstants must be scalar-packed on every side");
#endif

#ifdef RTX_HOST
}
#endif

#endif
