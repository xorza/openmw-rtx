#ifndef OPENMW_COMPONENTS_RTXVULKAN_SHADERS_LIB_DITHER_GLSL
#define OPENMW_COMPONENTS_RTXVULKAN_SHADERS_LIB_DITHER_GLSL

// The dither laid under a store that rounds: the picture's eight bits, and an HDR10 image's ten.

#include "bluenoise.glsl"
#include "scene.h"
#include "shared/tables.h"

/// The blue-noise tile, by its address.
layout(buffer_reference, scalar, buffer_reference_align = TABLE_ALIGN_ROWS) readonly buffer DitherTile
{
    float at[];
};

/// A triangular draw in minus one to one for `pixel` of frame `index`, which a pass scales by its store's step.
///
/// Triangular, because a step of uniform dither leaves the error's power following the signal, and a
/// triangle twice as wide makes the noise's power one whatever the value (Lipshitz, Wannamaker and
/// Vanderkooy, 1992).
float triangularAt(DitherTile tile, uvec2 pixel, uint index)
{
    const float tiled = tile.at[tileIndex(pixel, STREAM_DITHER)];
    const float centred = 2.0 * turnedTile(tiled, index, STREAM_DITHER) - 1.0;
    return sign(centred) * (1.0 - sqrt(1.0 - abs(centred)));
}

#endif
