#ifndef OPENMW_COMPONENTS_RTXVULKAN_SHADERS_LIB_BASIS_GLSL
#define OPENMW_COMPONENTS_RTXVULKAN_SHADERS_LIB_BASIS_GLSL

// Directions, with nothing of the frame block in them: a frame built on one axis, for anything that draws
// about a direction or lays a grid across one; and a normal turned to face the ray that found it.
//
// Its own file because a pass with no frame block wants it: `random.glsl` reaches the frame for its draws
// and `spriteshade.comp` has no frame at all.

/// A unit vector square to `axis`, to build a basis on: `axis` crossed into `z`, or into `x` where it stands
/// along `z`, **as the permutation each cross product comes to** and not as the product against a constant.
vec3 tangentTo(vec3 axis)
{
    return normalize(abs(axis.z) < 0.999 ? vec3(-axis.y, axis.x, 0.0) : vec3(0.0, -axis.z, axis.y));
}

/// The two unit vectors square to `axis` and to each other, `tangentTo` and the one across both: the frame
/// every direction drawn about an axis is laid in.
///
/// This frame and not Duff et al.'s branchless one, whose seam is the plane of `z = 0` — the plane every
/// vertical wall's normal lies in, and an interior is walls.
struct TangentFrame
{
    vec3 mTangent;
    vec3 mBitangent;
};

TangentFrame frameAbout(vec3 axis)
{
    const vec3 tangent = tangentTo(axis);
    return TangentFrame(tangent, cross(axis, tangent));
}

/// How squarely a shading normal has to face the ray that found its surface before `facingRay` tilts it
/// back: a wave facet toward the water's plane, a mapped normal toward the interpolated one, a lobe's
/// normal toward the plane.
const float MIN_FACING = 0.03;

/// A shading normal turned back toward `fallback` until it faces the ray that found it at `MIN_FACING`,
/// where it faced that ray less: Schüssler et al.'s problem, answered the cheap way.
///
/// @param fallback the normal that faces the ray, or faces it more — the water's plane, a solid's
///        interpolated normal. Where it does not face it either, the blend stops at it.
vec3 facingRay(vec3 normal, vec3 fallback, vec3 incident)
{
    const float facing = dot(-incident, normal);
    if (!(facing < MIN_FACING))
        return normal;

    // The dot is linear in the blend, so this is the exact fraction that brings it back to
    // `MIN_FACING` — solved rather than iterated.
    const float back = (MIN_FACING - facing) / max(dot(-incident, fallback) - facing, 1e-4);
    return normalize(mix(normal, fallback, clamp(back, 0.0, 1.0)));
}

/// Whether a direction drawn about the shading normal has gone behind the face it left by.
///
/// **The lobe is the shading normal's, and the triangle bounds it.** A normal on this content leans past its
/// own plane often enough to matter (four hits in a hundred by more than sixty degrees), and a direction
/// drawn past it sets off *into* the surface. Morrowind's rooms are sheets with no thickness, so such a ray
/// either leaves the building, where a room hands nothing back and the point goes dark, or lands on the far
/// face of the wall and hands back light the point cannot see.
///
/// **A caller takes nothing from such a direction**: it points at the inside of the surface.
///
/// @param plane the surface's `Surface::mGeometric` — or nothing at all for a point in a medium,
///        which has no triangle to be behind.
/// @param face which side `sampledFace` drew, which turns the plane along with the normal.
bool behindTheFace(vec3 towards, vec3 plane, float face)
{
    return dot(plane, plane) > 0.0 && face * dot(towards, plane) <= 0.0;
}

#endif
