#version 460

#extension GL_GOOGLE_include_directive : require

// A debug fragment, whole where it stands nearer than what the eye's ray met at its pixel, and as faint as it asks
// to be where it stands behind it.
//
// **The trace's depth and not a depth attachment**, because the picture has none: what is drawn under these
// lines was traced, and its distances are in `Channel::Surface` at the traced extent.

#include "colour.h"
#include "gbuffer.h"
#include "shared/line.h"
#include "shared/sets.h"

#include "lib/census.glsl"
#include "lib/pixels.glsl"

layout(push_constant, scalar) uniform Push
{
    LineConstants frame;
};

layout(set = SET_PASS, binding = LINE_BIND_SURFACE, GBUFFER_SURFACE) uniform readonly image2D surfaceChannel;

layout(location = 0) in vec3 inOffset;
layout(location = 1) in vec4 inColour;
layout(location = 2) in float inHidden;

layout(location = 0) out vec4 outColour;

/// How far the eye's ray went at the traced pixel `at`.
float tracedDistance(ivec2 at)
{
    const ivec2 inside = clamp(at, ivec2(0), ivec2(frame.mTraced) - 1);
    const ivec2 stored = channelAt(CHANNEL_SURFACE, inside, frame.mTraced.x, fieldSwapOf(frame.mFrame));
    return surfaceDistance(imageLoad(surfaceChannel, stored).y);
}

void main()
{
    // The traced texel under this fragment of the picture, nearest and not filtered: a distance
    // is not a quantity that averages. `tracedPixelUnder`, the one the puffs and the curve take.
    const ivec2 traced = ivec2(tracedPixelUnder(
        uvec2(gl_FragCoord.xy), frame.mExtent, frame.mTraced));

    // Or that both pixels beside it saw past: over water every other pixel stops at the surface and the ones
    // between look through it to the bed. A wall's edge has the open on one side alone. A pixel on the picture's
    // edge has one beside it, which answers for both.
    const float away = length(inOffset);
    const int last = int(frame.mTraced.x) - 1;
    const float beside = min(
        tracedDistance(traced + ivec2(traced.x == 0 ? 1 : -1, 0)),
        tracedDistance(traced + ivec2(traced.x == last ? -1 : 1, 0)));
    const bool seen = away <= max(tracedDistance(traced), beside);

    // Hidden by its alpha and not discarded: under the pass's `Over` blend an alpha of nought
    // leaves the pixel as it was, and a `discard` here is a demote the device is not asked for.
    outColour = vec4(displayGamma(inColour.rgb, frame.mInverseGamma), inColour.a * (seen ? 1.0 : inHidden));
    countNotFinite(outColour);
}
