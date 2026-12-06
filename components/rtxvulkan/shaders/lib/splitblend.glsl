#ifndef OPENMW_COMPONENTS_RTXVULKAN_SHADERS_LIB_SPLITBLEND_GLSL
#define OPENMW_COMPONENTS_RTXVULKAN_SHADERS_LIB_SPLITBLEND_GLSL

// **A split pixel is half its own path and half the other's**, which its neighbours in the other field
// followed: Quake II RTX's interleave (`checkerboard_interleave.comp`), each path having carried twice its
// share. `others` is the sum over the `taken` neighbours that join, one at the least. The one statement of
// the blend, for the frame composed whole and for the pass that blends a stage's tiles: two copies agreed
// only while both were edited.
vec3 splitBlended(const vec3 own, const vec3 others, const float taken)
{
    return 0.5 * own + 0.5 * (others / taken);
}

#endif
