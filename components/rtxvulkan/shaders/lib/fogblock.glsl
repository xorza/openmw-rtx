#ifndef OPENMW_COMPONENTS_RTXVULKAN_SHADERS_LIB_FOGBLOCK_GLSL
#define OPENMW_COMPONENTS_RTXVULKAN_SHADERS_LIB_FOGBLOCK_GLSL

// Which froxel of the fog volume an invocation of the two passes that trace it stands for.

#include "frame.glsl"
#include "pixels.glsl"

/// The froxel this invocation stands for, a workgroup a block of `block` of them, or false past the columns the
/// frame traces (`mFogTraced`).
bool fogFroxelOf(uvec3 block, out ivec3 froxel)
{
    const uint lane = gl_LocalInvocationIndex;
    const uvec3 local = uvec3(lane % block.x, lane / block.x % block.y, lane / (block.x * block.y));
    const uvec3 at = gl_WorkGroupID * block + local;
    froxel = ivec3(at);
    return !outsideOf(at.xy, frame.mFogTraced);
}

#endif
