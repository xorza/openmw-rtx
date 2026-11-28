#ifndef OPENMW_COMPONENTS_RTXVULKAN_SHADERS_LIB_GEOMETRY_GLSL
#define OPENMW_COMPONENTS_RTXVULKAN_SHADERS_LIB_GEOMETRY_GLSL

// What a hit is, before any material is read: which vertices, where between them, and the
// plane the triangle lies in.

#include "look.h"
#include "scene.h"
#include "tangent.h"
#include "bindings.glsl"

/// The triangle's two edges from its first corner, in the world.
struct TriangleEdges
{
    vec3 mFirst;
    vec3 mSecond;
};

TriangleEdges triangleEdges(vec3 corners[3], mat4x3 toWorld)
{
    return TriangleEdges(mat3(toWorld) * (corners[1] - corners[0]), mat3(toWorld) * (corners[2] - corners[0]));
}

/// Where in the shared vertex buffers the three corners of a mesh's triangle are.
///
/// **One block for the three indices**, because a mesh's index run never straddles one — the argument
/// `normalBlockOf` makes for the corners it hands back.
uvec3 triangleCorners(GpuMesh mesh, uint primitive)
{
    const uint triangle = mesh.mIndexOffset + primitive * 3u;
    IndexBlock block = indexBlockOf(triangle);
    const uint at = triangle % INDEX_BLOCK;

    return mesh.mVertexOffset + uvec3(block.at[at], block.at[at + 1u], block.at[at + 2u]);
}

/// What the three corners of a triangle hold, carried to where a hit landed on it from the two barycentrics
/// a query reports.
///
/// **Relative to the first corner, and not weighted by all three.** The first weight `1 - b.x - b.y` rounds
/// twice, so three weights need not sum to one and a value equal at every corner comes back an ulp or two
/// off (a tint of 1.0 as 0.99999994); a corner that agrees adds a difference of nought and returns exactly.
vec2 acrossTriangle(vec2 first, vec2 second, vec2 third, vec2 bary)
{
    return first + (second - first) * bary.x + (third - first) * bary.y;
}

vec3 acrossTriangle(vec3 first, vec3 second, vec3 third, vec2 bary)
{
    return first + (second - first) * bary.x + (third - first) * bary.y;
}

vec4 acrossTriangle(vec4 first, vec4 second, vec4 third, vec2 bary)
{
    return first + (second - first) * bary.x + (third - first) * bary.y;
}

/// One corner's share of `smoothLift`: the hit, `fromCorner` away from the corner, projected onto its
/// tangent plane where it lies under it, by the corner's barycentric `weight`.
vec3 cornerLift(vec3 normal, vec3 fromCorner, float weight)
{
    const vec3 unit = dot(normal, normal) > 0.0 ? normalize(normal) : vec3(0.0);
    return -unit * (weight * min(dot(fromCorner, unit), 0.0));
}

/// How far above a hit the surface its triangle's vertex normals describe stands: Hanika's offset (*Hacking
/// the Shadow Terminator*, Ray Tracing Gems II, ch. 4), which RTX Remix and Cycles build on.
///
/// **Three corners named rather than walked in arrays**, because a local array with a computed index is a
/// spill on this hardware (`SkyChoice` says so).
///
/// @param edges the triangle's, in the world.
/// @param normals the three corner normals, in the world, not unit, and turned to the side the ray
///        met. A zero normal is a corner with none, and projects nothing.
vec3 smoothLift(TriangleEdges edges, vec3 normals[3], vec2 bary)
{
    const vec3 fromFirst = edges.mFirst * bary.x + edges.mSecond * bary.y;
    return cornerLift(normals[0], fromFirst, 1.0 - bary.x - bary.y)
        + cornerLift(normals[1], fromFirst - edges.mFirst, bary.x)
        + cornerLift(normals[2], fromFirst - edges.mSecond, bary.y);
}

/// The texture coordinates of the triangle a hit landed on.
void triangleUvs(uvec3 corner, out vec2 uv[3])
{
    TexCoordBlock block = texCoordBlockOf(corner.x);
    const uvec3 at = corner % VERTEX_BLOCK;

    uv[0] = block.at[at.x];
    uv[1] = block.at[at.y];
    uv[2] = block.at[at.z];
}

/// Which set of texture coordinates `unit` reads off `mesh` — `GpuMesh::mUnitSets`: nought for the first, `k` for the
/// `k`th past it. Nought for every unit of a mesh that carries no set past the first.
uint setOfUnit(GpuMesh mesh, uint unit)
{
    return (mesh.mUnitSets >> (unit * UNIT_SET_BITS)) & UNIT_SET_MASK;
}

/// The same as `triangleUvs` off the mesh's set `set` (`setOfUnit`): the first, or the `set`th past it, which sits in
/// blocks of its own at the mesh's own offset, laid set after set — `GpuMesh::mExtraTexCoordOffset`. A mesh's run of
/// them stands in one block, so the first corner's block holds all three.
///
/// **Either set by one path**, its block and place chosen without a jump: a branch to the first set's read beside the
/// others' took the mapped landing kernel from 96 registers to 114 on the desk's card.
void triangleUvs(GpuMesh mesh, uint set, uvec3 corner, out vec2 uv[3])
{
    const bool extra = set != 0u;
    const uint shift = extra ? mesh.mExtraTexCoordOffset + (set - 1u) * mesh.mVertexCount - mesh.mVertexOffset : 0u;
    const uvec3 vertex = corner + shift;
    TexCoordBlock block = texCoordBlockOf(vertex.x, extra);
    const uvec3 at = vertex % VERTEX_BLOCK;

    uv[0] = block.at[at.x];
    uv[1] = block.at[at.y];
    uv[2] = block.at[at.z];
}

/// The corners of the triangle `corner` names, in the mesh's own space: the numbers its structure was
/// built over — a deforming mesh's this frame's pose (`poseBlockOf`), by its bind offset, and every
/// other mesh's its positions (`positionBlockOf`).
void trianglePositions(GpuMesh mesh, uvec3 corner, out vec3 position[3])
{
    const bool posed = mesh.mBindOffset != NO_RUN;
    const uvec3 id = posed ? corner - mesh.mVertexOffset + mesh.mBindOffset : corner;
    PositionBlock block = posed ? poseBlockOf(id.x) : positionBlockOf(id.x);
    const uvec3 at = id % VERTEX_BLOCK;

    position[0] = block.at[at.x];
    position[1] = block.at[at.y];
    position[2] = block.at[at.z];
}

/// The vertex normals of the triangle a hit landed on, in the mesh's own space and unit: a mesh with no
/// normals holds the word nought, which unpacks to zeros, and the caller reads those as "use the plane".
///
/// **A body's out of this slot's own blocks, and every other mesh's out of the ones every slot shares**, by
/// one id in one table: `GpuMesh::mNormalShift` moves a body's.
void triangleNormals(GpuMesh mesh, uvec3 corner, out vec3 normal[3])
{
    const uvec3 id = corner + mesh.mNormalShift;
    NormalBlock block = normalBlockOf(id.x);
    const uvec3 at = id % VERTEX_BLOCK;

    normal[0] = unpackNormal(block.at[at.x]);
    normal[1] = unpackNormal(block.at[at.y]);
    normal[2] = unpackNormal(block.at[at.z]);
}

/// The vertex tangents interpolated across the triangle, in the mesh's own space, with the bitangent's
/// handedness in `w` interpolated with them — which is what the rasterizer's `passTangent` is, and what
/// `normals.glsl` builds its frame from.
vec4 triangleTangent(GpuMesh mesh, uvec3 corner, vec2 bary)
{
    const uvec3 id = corner + mesh.mNormalShift;
    TangentBlock block = tangentBlockOf(id.x);
    const uvec3 at = id % VERTEX_BLOCK;

    return acrossTriangle(
        unpackTangent(block.at[at.x]), unpackTangent(block.at[at.y]), unpackTangent(block.at[at.z]), bary);
}

/// How far the point a hit landed on moved since the previous frame, in the mesh's own space.
///
/// **In object space, because a difference of two positions is exact there**: a body's coordinates are a few
/// hundred units, and the world's six-figure ones would spend a limb's step in rounding (`movedBy`'s argument).
///
/// @param corner the global vertex ids `triangleCorners` hands back, which are the mesh's
///        vertex offset plus the index within the mesh; the pose blocks are addressed by the
///        bind offset plus that index.
vec3 triangleDeformation(GpuMesh mesh, uvec3 corner, vec2 bary)
{
    const uvec3 posed = corner - mesh.mVertexOffset + mesh.mBindOffset;
    const uvec3 at = posed % VERTEX_BLOCK;
    PositionBlock now = poseBlockOf(posed.x);
    PositionBlock was = previousPoseBlockOf(posed.x);

    return acrossTriangle(now.at[at.x] - was.at[at.x], now.at[at.y] - was.at[at.y], now.at[at.z] - was.at[at.z], bary);
}

/// A vertex colour as a hit reads it: the colour whole, and what it tints a model by (`tintOf`).
struct TriangleColour
{
    vec3 mColour;
    vec3 mTint;
};

/// A vertex's colour out of its halves (`GpuVertexColour`), an exact conversion.
vec3 colourOf(GpuVertexColour packed)
{
    return vec3(unpackHalf2x16(packed.mRedGreen), unpackHalf2x16(packed.mBlue).x);
}

/// What a vertex colour tints a model by: its hue, each component divided by the largest and white where the
/// colour is black, which has no hue to keep, taken toward the colour whole by `VERTEX_COLOUR_SHARE`.
vec3 tintOf(vec3 colour)
{
    const float peak = max(max(colour.r, colour.g), colour.b);
    const vec3 hue = peak > 0.0 ? colour / peak : vec3(1.0);
    return mix(hue, colour, VERTEX_COLOUR_SHARE);
}

/// The vertex colour interpolated across the triangle a hit landed on, in linear light, whole and as its tint.
///
/// **White where the mesh brought none**: `MeshTable::writeVertices` fills an absent colour with ones.
///
/// **Interpolated in light, and not between two stored bytes**: the host decodes each vertex once
/// (`Rtx::MeshArrays::mColours`).
TriangleColour triangleColour(uvec3 corner, vec2 bary)
{
    ColourBlock block = colourBlockOf(corner.x);
    const uvec3 at = corner % VERTEX_BLOCK;

    const vec3 first = colourOf(block.at[at.x]);
    const vec3 second = colourOf(block.at[at.y]);
    const vec3 third = colourOf(block.at[at.z]);
    return TriangleColour(acrossTriangle(first, second, third, bary),
        acrossTriangle(tintOf(first), tintOf(second), tintOf(third), bary));
}

#endif
