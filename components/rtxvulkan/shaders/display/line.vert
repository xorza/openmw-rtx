#version 460

#extension GL_GOOGLE_include_directive : require

// A debug triangle's vertex in the world, projected through the frame's camera: `screenOf`, which is `rayAt` run
// backwards, handed to the rasterizer with `ahead` as the divide — which is Vulkan's clip space, and `+Y`
// down as the image is indexed.

#include "camera.h"
#include "shared/line.h"

#include "lib/census.glsl"

layout(push_constant, scalar) uniform Push
{
    LineConstants frame;
};

layout(location = LINE_ATTRIBUTE_POSITION) in vec3 inPosition;
layout(location = LINE_ATTRIBUTE_COLOUR) in vec4 inColour;
layout(location = LINE_ATTRIBUTE_HIDDEN) in float inHidden;

layout(location = 0) out vec3 outOffset;
layout(location = 1) out vec4 outColour;
layout(location = 2) out float outHidden;

void main()
{
    const vec3 offset = inPosition - frame.mOrigin;
    const Screen screen = screenOf(frame.mScreen, offset, vec2(1.0));

    gl_Position = vec4(screen.mAt, screen.mAhead - frame.mNear, screen.mAhead);

    outOffset = offset;
    outColour = inColour;
    outHidden = inHidden;

    countNotFinite(gl_Position);
    countNotFinite(outOffset);
    countNotFinite(outColour);
}
