#version 460

#extension GL_GOOGLE_include_directive : require

// A debug line as a quad `LINE_WIDTH` pixels wide: an instance a line, six corners an instance. The width is worked
// out here and not asked of the rasterizer, whose wide lines are a feature a device may lack and join as it likes.

#include "camera.h"
#include "shared/line.h"

#include "lib/census.glsl"

layout(push_constant, scalar) uniform Push
{
    LineConstants frame;
};

layout(location = LINE_ATTRIBUTE_POSITION) in vec3 inFrom;
layout(location = LINE_ATTRIBUTE_COLOUR) in vec4 inFromColour;
layout(location = LINE_ATTRIBUTE_HIDDEN) in float inFromHidden;
layout(location = LINE_ATTRIBUTES + LINE_ATTRIBUTE_POSITION) in vec3 inTo;
layout(location = LINE_ATTRIBUTES + LINE_ATTRIBUTE_COLOUR) in vec4 inToColour;
layout(location = LINE_ATTRIBUTES + LINE_ATTRIBUTE_HIDDEN) in float inToHidden;

layout(location = 0) out vec3 outOffset;
layout(location = 1) out vec4 outColour;
layout(location = 2) out float outHidden;

/// Two triangles over the quad: a corner's low bit is which end it stands at, and its high bit which side.
const uint CORNERS[6] = uint[6](0u, 1u, 2u, 2u, 1u, 3u);

void main()
{
    const vec3 from = inFrom - frame.mOrigin;
    const vec3 to = inTo - frame.mOrigin;

    // Cut at the near plane ahead of the divide, since the direction across the picture needs both ends on it.
    // A line wholly short of the plane keeps one point for both ends, and so no area.
    const float fromAhead = dot(from, frame.mScreen.mForward) - frame.mNear;
    const float toAhead = dot(to, frame.mScreen.mForward) - frame.mNear;
    const float reach = toAhead - fromAhead;
    const float crossing = clamp(-fromAhead / (reach == 0.0 ? 1.0 : reach), 0.0, 1.0);
    const bool shown = max(fromAhead, toAhead) > 0.0;
    const float begin = shown && fromAhead < 0.0 ? crossing : 0.0;
    const float end = shown && toAhead < 0.0 ? crossing : 1.0;

    const Screen first = screenOf(frame.mScreen, mix(from, to, begin), vec2(1.0));
    const Screen last = screenOf(frame.mScreen, mix(from, to, end), vec2(1.0));
    const vec2 extent = vec2(frame.mExtent);
    const vec2 run = shown ? pixelOfScreen(last, extent) - pixelOfScreen(first, extent) : vec2(0.0);
    const float pixels = length(run);
    const vec2 across = pixels > 0.0 ? vec2(-run.y, run.x) / pixels : vec2(0.0);

    const uint corner = CORNERS[gl_VertexIndex];
    const float along = (corner & 1u) == 0u ? begin : end;
    const float side = (corner & 2u) == 0u ? -0.5 : 0.5;
    const vec3 offset = mix(from, to, along);
    const Screen screen = screenOf(frame.mScreen, offset, vec2(1.0));

    const vec2 aside = across * (side * LINE_WIDTH) * 2.0 / extent;
    gl_Position = shown
        ? vec4(screen.mAt + aside * screen.mAhead, screen.mAhead - frame.mNear, screen.mAhead)
        : vec4(0.0, 0.0, 0.0, 1.0);

    outOffset = offset;
    outColour = mix(inFromColour, inToColour, along);
    outHidden = mix(inFromHidden, inToHidden, along);

    countNotFinite(gl_Position);
    countNotFinite(outOffset);
    countNotFinite(outColour);
}
