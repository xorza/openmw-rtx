#ifndef OPENMW_COMPONENTS_RTXVULKAN_SHADERS_LIB_UPSCALEMASKS_GLSL
#define OPENMW_COMPONENTS_RTXVULKAN_SHADERS_LIB_UPSCALEMASKS_GLSL

// The masks the upscaler reads beside a pixel's light, for the modules that write a pixel of the frame: what
// composes it (`resolve.glsl`) and the split blend. The including module declares `stageRecord` and
// `upscaleMasks` by those names, where its own bindings put them.

#include "colour.h"
#include "gbuffer.h"
#include "look.h"

#include "census.glsl"
#include "stagerecord.glsl"

/// Writes what the upscaler is told its motion vector does not describe at the pixel `at`, whose record is
/// stored at `stored` (`CHANNEL_UPSCALE_MASKS`): the layers' light, which moves as the nearest layer does,
/// against `light`, the whole pixel's as this pass composed it; and the water's share, which the trace
/// measured.
void storeUpscaleMasks(ivec2 at, ivec2 stored, vec3 light)
{
    const StageRecord record = unpackStageRecord(imageLoad(stageRecord, stored));
    // Floored only so a black pixel divides by something: any layer's light over it then gives the
    // ceiling of one, which the `min` holds the share to whatever the floor is.
    const float lit = max(dot(light, LUMINANCE_WEIGHTS), 1e-6);
    const float paneMisMoved = min(record.mPaneOwn / lit, 1.0) * record.mPaneApart;
    RTX_STORE_COUNTED(upscaleMasks, at,
        vec4(min(vec2(paneMisMoved, record.mWaterMisMoved), vec2(UPSCALE_MASK_CEILING)), 0.0, 0.0))
}

#endif
