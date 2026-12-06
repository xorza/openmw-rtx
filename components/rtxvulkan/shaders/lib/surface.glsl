#ifndef OPENMW_COMPONENTS_RTXVULKAN_SHADERS_LIB_SURFACE_GLSL
#define OPENMW_COMPONENTS_RTXVULKAN_SHADERS_LIB_SURFACE_GLSL

// What a ray found, resolved down to the inputs shading needs: the committed triangle read off the scene's
// own vertices (`committedHit`), and the surface it is (`resolve`). **No ray query here**, so what only shades
// a surface takes no traversal with it (`traversal.glsl`).

#include "shared/traceconstants.h"
#include "colour.h"
#include "gbuffer.h"
#include "look.h"
#include "scene.h"
#include "shared/ground.h"
#include "basis.glsl"
#include "bindings.glsl"
#include "geometry.glsl"
#include "ground.glsl"
#include "material.glsl"
#include "random.glsl"
#include "share.glsl"
#include "texturing.glsl"
#include "variants.glsl"

/// Where a ray leaving a surface along `direction` starts: `point` pushed off its triangle by `step`, on
/// the side `direction` leaves by — and the ray then starts at nought.
///
/// **Not a distance skipped at the start**, which skipped what stood there: a unit of it let the floor at a
/// wall's foot take the sun through the wall and lost every contact shadow nearer than a unit.
///
/// @param step the triangle's unit normal, either way round, times how far the point can stand off
///        the triangle: `stepOf`. Nought for a point in the air, which has no surface to leave and
///        starts where it is.
vec3 leaveSurface(vec3 point, vec3 step, vec3 direction)
{
    return point + (dot(direction, step) < 0.0 ? -step : step);
}

/// The facet's cosine to a light from which a shadow ray leaves from the facet and not from the surface the vertex
/// normals describe (`liftedToward`): Cycles' shadow terminator geometry offset, which it defaults to a tenth.
///
/// **A half, for Morrowind's coarse rocks**: at a tenth the Seyda Neen boulder's facets cast hard wedges on each other
/// that its normals round over, and at a half they are gone while a wall facing the sun still takes its ledge's shadow.
const float LIFT_TERMINATOR = 0.5;

/// Where a shadow ray toward `towards` leaves from: `point` lifted by `lift` (`Surface::mLift`) in full where the light
/// stands at or past the facet's terminator, and not at all where the facet faces it by `LIFT_TERMINATOR` or more,
/// in a line between.
///
/// **Only toward the terminator, as Cycles fades it** (`shadow_ray_offset`): the lift is the curve the vertex
/// normals describe, which stands off a large triangle by as much as its normals lean, and leaving from there on
/// every ray took the sun past a ledge's lip to the wall under it at Seyda Neen, the lift there over sixteen units.
/// The facet faces such a light, so its own shadow rays need none; refused: the lift on every ray (Hanika's chapter
/// as written), which is that leak.
///
/// @param step the facet's step (`stepOf`), turned out of the side the ray met as `lift` is; nought in the air,
///        where `lift` is nought too.
/// @param towards the light's direction, of any length.
vec3 liftedToward(vec3 point, vec3 lift, vec3 step, vec3 towards)
{
    const float reach = LIFT_TERMINATOR * length(step) * length(towards);
    const float share = reach > 0.0 ? clamp(1.0 - dot(step, towards) / reach, 0.0, 1.0) : 1.0;
    return point + lift * share;
}

/// What `Hit::mRelief` holds where no march through the hit's relief was stored: `resolve` marches it. Past
/// any march's answer, which a texture's side bounds (`reliefToward`).
const float RELIEF_UNMARCHED = 3.0e38;

/// What `resolve` reads of a hit's normal map, a constant of each call so a stage compiles only what it reads:
/// `NORMAL_MAP_MARCHES`, the trace's, which marches a relief it finds unmarched; `NORMAL_MAP_STORED`, a stage's,
/// whose hit carries the march the trace stored; or `NORMAL_MAP_UNREAD`, a bounce's landing's, which is no picture
/// and reads no normal map and so no relief: the interpolated normal, as Unreal's ray-traced path drops a material's
/// normal map (the Ray Tracing Quality Switch), and one landing pipeline for a scene with a relief and one without.
const uint NORMAL_MAP_MARCHES = 0u;
const uint NORMAL_MAP_STORED = 1u;
const uint NORMAL_MAP_UNREAD = 2u;

/// What `reliefToward` answers a relief held flat, or met edge on: its shift alone, at `height`.
vec2 reliefShiftOf(float height)
{
    return vec2(height * PARALLAX_SCALE + PARALLAX_BIAS, 0.0);
}

/// The triangle a traversal committed, placed in the world, before any material is read off it.
///
/// **Geometry, and no material**: the triangle off the instance's row and the scene's own vertices
/// (`committedHit`).
struct Hit
{
    bool mHit;

    /// Which row of the instance table this came off, which is the custom index the build wrote and
    /// not the structure's own.
    uint mInstance;

    /// Which row of the mesh table the instance wears, read off the instance here for the corners
    /// and carried out so `resolve` reads the mesh row once and not the instance's for it again.
    uint mMesh;

    /// Where in the shared vertex buffers this triangle's three corners are, already global.
    ///
    /// **Resolved in `committedHit` and carried out, rather than the primitive index**: the index block is
    /// read there anyway, to interpolate the shading normal while the object-to-world matrix is in scope, and
    /// `resolve` would read the same block for the same three numbers. Neutral in time, and kept to avoid
    /// the duplication.
    uvec3 mCorner;

    vec2 mBary;
    float mDistance;

    /// Where the ray met the triangle, in the world: the corners' mix by the weights, carried
    /// through the placement. **Off the triangle and not off the ray**, whose rounding grows with
    /// its length and with how far its origin stands.
    vec3 mPosition;

    /// How far `mPosition` can stand off its triangle along the triangle's normal, either way: the
    /// rounding of the mix, of the placement, and of the card's own test of a ray against the
    /// triangle. What a ray leaving here steps off by (`leaveSurface`).
    float mRounding;

    /// How wide the ray's cone was where it landed.
    float mFootprint;

    /// The triangle's two edges in world space, whose cross product is twice its area along its plane's
    /// normal.
    ///
    /// **Made here rather than carried as three corners**, because nothing past `committedHit`, which reads
    /// the corners off the scene's vertices, wants them.
    TriangleEdges mEdges;

    /// The vertex normal interpolated across the triangle, in world space — or nought where the mesh
    /// carries none, which `resolve` reads as "use the plane".
    ///
    /// **Three floats where the transform they came through is nine**: the object-to-world matrix only brings
    /// this one vector across, so the vector is what a `Hit` carries and not the matrix. Not unit: `resolve`
    /// normalises it, and the uniform scale in the transform drops out there.
    vec3 mShading;

    /// The vertex tangent interpolated across the triangle, in world space, with the bitangent's
    /// handedness in `w` — or nought where the mesh carries none, which is every vanilla mesh.
    /// Brought across here for the reason `mShading` is: the matrix does not survive the call.
    vec4 mTangent;

    /// How the vertex normal at the second corner and at the third differs from the first's, in world space
    /// and not unit, as `mShading` is interpolated from them — nought where the mesh carries no normals.
    vec3 mSecondTurn;
    vec3 mThirdTurn;

    /// How far toward the eye a march through the hit's relief already showed its texture
    /// (`Surface::mRelief`), which a stage reads back off the trace's (`storedHitOf`), or
    /// `RELIEF_UNMARCHED` for `resolve` to march.
    float mRelief;
};

/// A ray that committed nothing, as far away as anything can be.
Hit noHit()
{
    Hit hit;
    hit.mHit = false;
    hit.mInstance = 0u;
    hit.mMesh = 0u;
    hit.mCorner = uvec3(0u);
    hit.mBary = vec2(0.0);
    hit.mDistance = frame.mReach;
    hit.mPosition = vec3(0.0);
    hit.mRounding = 0.0;
    hit.mFootprint = 0.0;
    hit.mEdges = TriangleEdges(vec3(0.0), vec3(0.0));
    hit.mShading = vec3(0.0);
    hit.mTangent = vec4(0.0);
    hit.mSecondTurn = vec3(0.0);
    hit.mThirdTurn = vec3(0.0);
    hit.mRelief = RELIEF_UNMARCHED;

    return hit;
}

/// Where a hit stands and how far that can be off its triangle: `Hit::mPosition` and `Hit::mRounding`.
struct HitPlace
{
    vec3 mPosition;
    float mRounding;
};

/// The place of the point `bary` of the triangle `corners`, carried into the world.
///
/// **NVIDIA's bound for a hardware traversal** (*Solving Self-Intersection Artifacts in DirectX Raytracing*,
/// NVIDIA developer blog, 2022), the one that holds on a card whose own ray-triangle test rounds: the point
/// is mixed in the mesh's own space, base corner last, and carried into the world with the translation last;
/// its error is bounded in the mesh's space by the corner's size and the triangle's extent (`c1` covers
/// RTX's test, and the article says the bound is the hardware's) and in the world by the placement's.
HitPlace placeOf(vec3 corners[3], vec2 bary, mat4x3 toWorld, mat4x3 toObject)
{
    const float c0 = 5.9604644775390625e-8;
    const float c1 = 1.788139769587360206060111522674560546875e-7;
    const float c2 = 1.19209317972490680404007434844970703125e-7;

    const vec3 first = corners[1] - corners[0];
    const vec3 second = corners[2] - corners[0];
    const vec3 local = corners[0] + (first * bary.x + second * bary.y);
    const mat3 turn = mat3(toWorld);
    const vec3 placed = toWorld[3] + (turn[0] * local.x + (turn[1] * local.y + turn[2] * local.z));

    const vec3 crossed = cross(first, second);
    const vec3 sizes = abs(first) + abs(second) + abs(abs(first) - abs(second));
    const float extent = max(max(sizes.x, sizes.y), sizes.z);
    const mat3 back = mat3(toObject);
    const vec3 localError = c0 * abs(corners[0]) + c1 * extent
        + c2 * (mat3(abs(back[0]), abs(back[1]), abs(back[2])) * abs(placed) + abs(toObject[3]));
    const vec3 placedError
        = c1 * (mat3(abs(turn[0]), abs(turn[1]), abs(turn[2])) * abs(local)) + c2 * abs(toWorld[3]);

    const vec3 normal = transpose(back) * crossed;
    const float lengthSquared = dot(normal, normal);
    const float scale = lengthSquared > 0.0 ? inversesqrt(lengthSquared) : 0.0;
    return HitPlace(placed, scale * dot(localError, abs(crossed)) + dot(placedError, abs(normal * scale)));
}

/// The committed intersection, read off the query and put into world space.
///
/// **Its corners off the scene's own vertices** (`trianglePositions`), the numbers its structure was built
/// over, where a query's position fetch would read them: AMD's Windows driver fetches a committed triangle's
/// corners wrong, another triangle's along the ray or a confirmed one's turned
/// (`docs/research/2026-10-19-amd-windows-driver-faults.md`).
///
/// **Its transforms off the instance's row** (`GpuInstance::mToWorld`, `mToObject`), the top level's own and
/// its inverse and not the query's: a stage resolves a hit the trace stored with no query at all
/// (`storedSolidOf`), and the two must read the same numbers.
Hit committedHit(uint instance, uint primitive, vec2 bary, float distance, float footprint)
{
    Hit hit;
    hit.mHit = true;
    hit.mInstance = instance;
    hit.mBary = bary;
    hit.mDistance = distance;
    hit.mFootprint = footprint;
    hit.mRelief = RELIEF_UNMARCHED;

    // **The vertex fetches a hit takes, here so that the transform need not survive the call.** The test is
    // on the mesh's own normal rather than on the transformed one: a mesh with no normals stores zeros, and
    // a scale that shrank a real normal past the threshold would otherwise change which branch it took.
    //
    // **The inverse where the place reads it, and not beside the transform**: nothing else reads it, and made
    // ahead of the mesh's fetches it held `panes` with a mod's maps at 234 registers of 192 on AMD's Windows
    // driver (`docs/research/2026-12-06-panes-registers-at-a-step.md`).
    const GpuInstance placement = instanceAt(instance);
    const mat4x3 toWorld = toWorldOf(placement);
    hit.mMesh = placement.mMesh;
    const GpuMesh mesh = meshAt(hit.mMesh);
    hit.mCorner = triangleCorners(mesh, primitive);

    vec3 corners[3];
    trianglePositions(mesh, hit.mCorner, corners);
    hit.mEdges = triangleEdges(corners, toWorld);
    const HitPlace place = placeOf(corners, bary, toWorld, toObjectOf(placement));
    hit.mPosition = place.mPosition;
    hit.mRounding = place.mRounding;

    vec3 normals[3];
    triangleNormals(mesh, hit.mCorner, normals);
    const vec3 shading = acrossTriangle(normals[0], normals[1], normals[2], bary);
    const bool carried = dot(shading, shading) > 1e-8;
    hit.mShading = carried ? mat3(toWorld) * shading : vec3(0.0);
    hit.mSecondTurn = carried ? mat3(toWorld) * (normals[1] - normals[0]) : vec3(0.0);
    hit.mThirdTurn = carried ? mat3(toWorld) * (normals[2] - normals[0]) : vec3(0.0);

    // **Three more words, and only off a mesh that carries them.** The bit is on the row this already
    // read, so a hit on anything no normal map is read through — every hit in a vanilla scene —
    // pays one test and no fetch.
    hit.mTangent = vec4(0.0);
    if (HAS_MAPS && (mesh.mShape & MESH_TANGENTS) != 0u)
    {
        const vec4 tangent = triangleTangent(mesh, hit.mCorner, bary);
        hit.mTangent = vec4(mat3(toWorld) * tangent.xyz, tangent.w);
    }

    return hit;
}

/// Whether a ray met something, where the hit stands and how far it can stand off its triangle, the cone's
/// width there and the distance: the part of `committedHit` a walk that only leaves a surface or measures how
/// far it went reads (`stepWater`), with none of the normals or the tangent a `Surface` is resolved from.
///
/// **So a walk carries no `Surface` through the traversals it asks**: a resolved surface held across a ray
/// query is twenty-odd scalars more of every live state, which held the water's kernel past its ceiling on
/// AMD's Windows driver (248 registers of 244).
struct PlacedHit
{
    bool mHit;
    vec3 mPosition;
    float mRounding;
    float mFootprint;
    float mDistance;
};

/// What a ray found, resolved down to the inputs shading needs.
struct Surface
{
    bool mHit;

    /// Whether what the ray met is the ground itself rather than something standing on it.
    ///
    /// **What `BOUNCE_REACH` is allowed to hand the sky.** A draw about open ground reaches it whatever
    /// stands nearby; the same draw about a wall spends half of itself on whatever the wall belongs to. A
    /// material with a layer stack is ground, and only ground has one.
    bool mGround;

    vec3 mPosition;

    /// The shading normal, turned to the side of the triangle's plane the ray arrived on.
    vec3 mNormal;

    /// The interpolated normal, turned as `mNormal` is, before any map: `mNormal` wherever there is no map.
    vec3 mSmooth;

    /// Which way the ray that found this surface was travelling, which is what the lobe is
    /// evaluated against: the eye's own ray, a bounce, a reflection.
    vec3 mIncident;

    /// How far `mPosition` can stand off its triangle: `Hit::mRounding`.
    float mRounding;

    /// The triangle's own plane, turned the same way `mNormal` is.
    ///
    /// **What a bounce is bounded by, and what a sheet takes a light's side from.** A shading normal leans off
    /// its own triangle wherever the content faceted a curve, so it would aim a bounce into the floor the
    /// bounce left; the plane does not. It is turned rather than left as the winding wound it, so a caller
    /// has one vector meaning "out of this surface" and no side of its own to work out.
    vec3 mGeometric;

    /// The diffuse albedo: the texture's for a vanilla surface, and `(1 - metal)` of the
    /// authored base colour for one with a specular map.
    vec3 mAlbedo;

    /// The same texture under the ambient colour, `GpuMaterial::mAmbientColour`: what the fill and
    /// the ambient at a path's end are reflected by, as the rasterizer reflects its ambient term.
    /// Changed after the tint wherever `mAlbedo` is, so the two part only by their colours.
    vec3 mAmbientAlbedo;

    /// The reflectance at normal incidence, `F0`: nought for a vanilla surface, which reflects
    /// nothing — `DIELECTRIC_F0` says why — and the base colour's mix toward `DIELECTRIC_F0` by the
    /// map's metalness for one with a specular map.
    vec3 mSpecular;

    /// The perceptual roughness the map paints, and one where there is no map, which is what a
    /// Lambert surface is.
    float mRoughness;

    /// How much of the indirect light the relief a specular map paints lets in: its blue, and one where
    /// there is none. Past `mAlbedo` and `mAmbientAlbedo` because neither says it: a lamp and the sun light
    /// the same crack by them, and Night-Eye's lift is held to no occlusion. `occludedAlbedo` applies it to the
    /// diffuse half and `occludedLobe` to the lobe's.
    float mOcclusion;

    /// The material's own glow, as a lighting term, in the original's units: one is what a fully lit surface reached
    /// there. See `GpuMaterial::mEmissiveColour`.
    vec3 mEmissiveColour;

    /// What its emissive map adds past the albedo, in the original's units.
    vec3 mEmitted;

    /// What its sphere-mapped sheet adds past the albedo where the frame does not light the sheets (`sheetAt`), in
    /// the original's units.
    vec3 mSheetAdded;

    float mDistance;

    /// Which row of the instance table this came off, so the frame can ask where it used to be.
    uint mInstance;

    /// How wide the ray's cone was where it landed. Everything sampled here was averaged over it,
    /// and so is everything the light arriving here was.
    float mFootprint;

    /// How much of this surface is there, where the ray met it. One for everything that is all there, which
    /// is nearly everything.
    float mOpacity;

    /// Whether the content doubled this mesh for its back — `MESH_SHEET` — and so lit it from both
    /// faces: what takes a light's side from `mGeometric` and not from `mSmooth` (`facingOf`).
    bool mSheet;

    /// How far above this point the surface the vertex normals describe stands — `smoothLift` — which a
    /// light's shadow ray leaves from by how near the light stands to the facet's terminator (`liftedToward`).
    vec3 mLift;

    /// What light on the far side of this surface is worth to the side the ray met, against the same light
    /// on the near side. Nought for everything solid; `SHEET_TRANSMISSION` for a leaf.
    ///
    /// **Two facts and neither alone is a leaf.** The mesh says the content doubled it for its back —
    /// `MESH_SHEET` in `GpuMesh::mShape` — and the material says it carries a mask. A tabard is doubled and
    /// has none, and is cloth lit from the side it is seen from; a pane carries a mask and is not doubled,
    /// and passes light by its opacity rather than by this.
    float mTransmission;

    /// Whether the lamps light this surface: false under `MATERIAL_NO_LAMPS`, where `weighLamps`
    /// and `darkeningAt` walk an empty run.
    bool mLampLit;

    /// How far toward the eye its relief showed its texture, in the texture's own units along the eye's
    /// lean in the relief's frame (`reliefToward`): the march's answer, or the shift's where the march
    /// took no step, and nought where no relief was read, which the trace stores for the stages after it
    /// (`storeSolidHit`).
    float mRelief;

    /// Where its relief showed the eye its texel, which a light's march through it starts from (`reliefLit`),
    /// or none.
    ReliefSite mReliefSite;

    /// How much deeper the texel its relief showed stands than the triangle, in the units of the sheet the march
    /// read (`reliefToward`'s `y`), which `reliefDepthOf` carries into the world: what the eye's motion and its
    /// distance are measured to (`storedMotionOf`). Nought where the march took no step, so a relief a tuple
    /// marches and one it shifts stand at one distance where both shift, and nought off a stored hit, which the
    /// direct stage marched. Carried in the world here, it held that stage a tier of registers up
    /// (`docs/research/2026-11-19-one-kernel-registers.md`).
    float mReliefMarched;
};

/// A ray that met nothing, as far away as anything can be: what `resolveAsked` answers with for a
/// miss, and what `resolve` fills in from for a hit.
Surface noSurface(vec3 origin)
{
    Surface surface;
    surface.mHit = false;
    surface.mGround = false;
    surface.mPosition = origin;
    surface.mRounding = 0.0;
    surface.mNormal = vec3(0.0, 0.0, 1.0);
    surface.mSmooth = vec3(0.0, 0.0, 1.0);
    surface.mIncident = vec3(0.0, 0.0, -1.0);
    surface.mGeometric = vec3(0.0, 0.0, 1.0);
    surface.mAlbedo = vec3(0.0);
    surface.mAmbientAlbedo = vec3(0.0);
    surface.mSpecular = vec3(0.0);
    surface.mRoughness = 1.0;
    surface.mOcclusion = 1.0;
    surface.mEmissiveColour = vec3(0.0);
    surface.mEmitted = vec3(0.0);
    surface.mSheetAdded = vec3(0.0);
    surface.mDistance = frame.mReach;
    surface.mInstance = 0u;
    surface.mFootprint = 0.0;
    surface.mOpacity = 1.0;
    surface.mSheet = false;
    surface.mLift = vec3(0.0);
    surface.mTransmission = 0.0;
    surface.mLampLit = true;
    surface.mRelief = 0.0;
    surface.mReliefSite = noReliefSite();
    surface.mReliefMarched = 0.0;

    return surface;
}

/// The step a ray leaving `surface` takes off its triangle, for `leaveSurface`: the plane times how
/// far the point can stand off it.
vec3 stepOf(Surface surface)
{
    return surface.mGeometric * surface.mRounding;
}

/// The frame a ground stack's layers share about the interpolated `normal`: the tangent the chunk's x, which
/// is the world's, less its part along the normal, and the bitangent `cross(N, T)`. A heightfield's normal
/// leans up, so x is never along it.
///
/// **Not `terrain.vert`'s frame**, whose bitangent is `cross(N, x)`, `sqrt(1 - Nx²)` long: on a slope
/// down x a replacer's map tilted the normal 0.71 as far across the slope as along it at 45 degrees.
///
/// **Down y where x is the normal itself**, a face of ground along ±x, where x less its part along the
/// normal is nought and its normalisation a NaN in every history that read it. The axis is selected before
/// the one projection, which carried twice held 256 bytes more of the water's walk in shared memory on
/// NVIDIA's.
struct LayerFrame
{
    vec3 mTangent;
    vec3 mBitangent;
};

LayerFrame layerFrameOf(vec3 normal)
{
    const vec3 across = abs(normal.x) < 1.0 ? vec3(1.0, 0.0, 0.0) : vec3(0.0, 1.0, 0.0);
    const vec3 tangent = normalize(across - normal * dot(normal, across));
    return LayerFrame(tangent, cross(normal, tangent));
}

/// The plane of the corners a hit carries (`committedHit`), unit, and up where the triangle has no area.
vec3 planeOf(TriangleEdges edges)
{
    const vec3 crossed = cross(edges.mFirst, edges.mSecond);
    return dot(crossed, crossed) > 0.0 ? normalize(crossed) : vec3(0.0, 0.0, 1.0);
}

/// The plane of the triangle `primitive` of the instance in row `instance`, in the world, as `committedHit` takes
/// its edges and `planeOf` its normal, with nothing else of the hit read.
vec3 trianglePlaneOf(uint instance, uint primitive)
{
    const GpuInstance placement = instanceAt(instance);
    const GpuMesh mesh = meshAt(placement.mMesh);
    vec3 corners[3];
    trianglePositions(mesh, triangleCorners(mesh, primitive), corners);
    return planeOf(triangleEdges(corners, toWorldOf(placement)));
}

/// The normal a hit's vertices carry, unit, or its plane `plane` where they carry none.
vec3 carriedNormalOf(Hit hit, vec3 plane)
{
    return dot(hit.mShading, hit.mShading) > 0.0 ? normalize(hit.mShading) : plane;
}

/// Whether a hit on `material` resolved at `detailed` reads the ground's layers summed, and their sheet (`resolve`),
/// or one sheet of its own.
bool readsStack(GpuMaterial material, bool detailed)
{
    return (material.mFlags & MATERIAL_STACKED) != 0u || ((material.mFlags & MATERIAL_STACKED_SEEN) != 0u && detailed)
        || (material.mLayerCount > 0u && !holdsTexture(material.mDiffuse));
}

/// Whether a hit resolved at `detailed` by a call that reads `normalMap` reads normal maps at all, its own or a
/// stack's layers': a picture's, but a bounce's landing's (`NORMAL_MAP_UNREAD`).
bool readsNormalMaps(bool detailed, uint normalMap)
{
    // The call's constant first, so a call that reads none leaves no test of a specialization constant behind.
    return normalMap != NORMAL_MAP_UNREAD && HAS_MAPS && detailed;
}

/// Whether a hit reads its material's normal map (`readsNormalMaps`), of a material that wears one, on a mesh
/// that carries tangents.
bool readsNormalMap(Hit hit, GpuMaterial material, bool detailed, uint normalMap)
{
    return readsNormalMaps(detailed, normalMap) && holdsTexture(material.mNormal)
        && dot(hit.mTangent.xyz, hit.mTangent.xyz) > 0.0;
}

/// The frame a hit's normal map is read through, as `normals.glsl` builds it: the tangent unit, the bitangent
/// `cross(N, T) * w`, and the interpolated normal `normal`, with no orthogonalisation between them — which is
/// what the maps were checked against.
struct MapFrame
{
    vec3 mTangent;
    vec3 mBitangent;
    vec3 mNormal;
};

MapFrame mapFrameOf(Hit hit, vec3 normal)
{
    const vec3 tangent = normalize(hit.mTangent.xyz);
    return MapFrame(tangent, cross(normal, tangent) * hit.mTangent.w, normal);
}

/// Shifts `point`, where a hit lands on its material's own sheet, toward the eye by its normal map's height
/// (`MATERIAL_PARALLAX`), so every read on the sheet after it lands where the relief puts it: the map itself, the
/// albedo, the opacity, and the specular, emissive and dark maps. **Marched through the relief** where the scene
/// has one that spans more than one height (`HAS_RELIEF`), read back where the trace marched it already
/// (`Hit::mRelief`), and shifted and not marched for a stored hit nothing marched (`NORMAL_MAP_STORED`).
///
/// **One statement of the shift, for the resolve and for a peel that weighs a layer by its opacity alone**
/// (`layerWeightOf`): the two read one texel.
///
/// @param eye the way to the eye in the relief's frame (`ReliefFrame`), and `bounds` the heights the march spans
///        (`reliefBoundsOf`).
/// @return how far toward the eye the relief showed its texture, and by how much deeper it stood
///         (`reliefDepthOf`): noughts in a scene with no relief to march.
vec2 shiftToRelief(inout TexturePoint point, Hit hit, GpuMaterial material, vec3 eye, vec2 bounds, uint normalMap)
{
    const float height = sampleAt(material.mNormal, point).a;

    // **The march its own branch, ahead of the shift's and not inside it**, so a tuple with no relief
    // compiles the shift's branch unchanged (`HAS_RELIEF`).
    if (HAS_RELIEF)
    {
        const vec2 shown = hit.mRelief != RELIEF_UNMARCHED ? vec2(hit.mRelief, 0.0)
            : normalMap == NORMAL_MAP_STORED ? reliefShiftOf(height)
                                            : reliefToward(reliefMapOf(material.mNormal), bounds, point, eye, height);
        point.mAt += eye.xy * shown.x;
        return shown;
    }

    point.mAt += parallaxShift(eye, height);
    return vec2(0.0);
}

/// What a hit is made of.
///
/// **Everything a hit leads to and nothing the traversal already answered.** Every table this reads is keyed
/// on where the ray landed (the instance, its mesh, its material, its textures), and `Hit` is what the
/// traversal answered.
///
/// @param detailed whether the hit is a picture: the eye's own, a reflection's, the bed under a
///        waterline — `traceAsk`'s `draws`. **A diffuse bounce's far hit is not**, and reads no normal
///        map and no parallax: what it sends back is averaged over a hemisphere and then filtered,
///        and relief read there moved nothing a 1024-frame reference could tell from its own noise,
///        at Balmora or in the census office. The albedo, the reflectance and the roughness are read
///        either way, because the energy the hit sends back is theirs.
/// @param normalMap `NORMAL_MAP_MARCHES`, `NORMAL_MAP_STORED` or `NORMAL_MAP_UNREAD`, a constant of the call.
Surface resolve(Hit hit, vec3 origin, vec3 direction, bool detailed, uint normalMap)
{
    Surface surface = noSurface(origin);

    if (!hit.mHit)
        return surface;

    surface.mHit = true;
    surface.mDistance = hit.mDistance;
    surface.mPosition = hit.mPosition;
    surface.mRounding = hit.mRounding;
    surface.mIncident = direction;

    surface.mFootprint = hit.mFootprint;

    surface.mInstance = hit.mInstance;

    const GpuInstance instance = instanceAt(surface.mInstance);
    const GpuMesh mesh = meshAt(hit.mMesh);
    const uvec3 corner = hit.mCorner;

    // The plane of the corners `committedHit` read, where the vertices' own normals are a fetch and
    // are better where they are.
    surface.mGeometric = planeOf(hit.mEdges);

    // Every texture read below shares this hit's triangle and this ray: a chunk's whole layer stack,
    // the opacity a pane pays for, and the emissive map.
    const SurfaceCone cone = surfaceConeAt(hit.mEdges, direction);

    const vec3 normal = carriedNormalOf(hit, surface.mGeometric);

    // What the footprint averages of the mesh's own bend, and below of what the normal maps' levels
    // lost, which together widen the lobe once the roughness is read.
    float lostSlopes = slopesUnder(cone, hit.mSecondTurn, hit.mThirdTurn, hit.mShading, surface.mFootprint);

    // **Which side the ray met is the plane's answer, and the shading normal is not allowed to give a
    // different one.** Morrowind's vertex normals are authored coarsely enough to point clean through their
    // own triangle: a stretch of the floor in the Seyda Neen customs office interpolates to one aimed at the
    // ground, on a quad whose plane is level to a hundredth. Turned to face the *ray* that normal stays
    // pointing down, and a floor with a normal under it drops every lamp overhead on the cosine and sends its
    // bounce into itself.
    //
    // **Turned round, a smooth surface seen from its back stays smooth**: its whole field of normals turns, as
    // the inside of a chamber seen from without does. **Groundcover's is mirrored through the plane** instead,
    // its part through the card flipped and its part along it kept: a card's normals are authored pointing up
    // as the ground's are, nearly in the card's own plane, so turned round they pointed down on the card's back
    // and half a groundcover mod's cards drew black (issue 59, Aesthesia's and Remiros' grass). Mirrored, every
    // surface's would facet where its triangles' planes part.
    surface.mGeometric = faceforward(surface.mGeometric, direction, surface.mGeometric);
    const bool turned = dot(normal, surface.mGeometric) < 0.0;
    surface.mNormal = turned ? -normal : normal;

    // Groundcover's mirrored out of what was turned, from the turned normal and the plane alone, both of which
    // stand here anyway, so the normal as carried is held past the material's read by nothing.
    const GpuMaterial material = materialAt(instance.mMaterial);
    const bool groundcover = (material.mFlags & MATERIAL_GROUNDCOVER) != 0u;
    if (turned && groundcover)
        surface.mNormal = surface.mGeometric * (2.0 * dot(surface.mNormal, surface.mGeometric)) - surface.mNormal;
    surface.mSmooth = surface.mNormal;

    surface.mGround = material.mLayerCount > 0u;

    surface.mSheet = (mesh.mShape & MESH_SHEET) != 0u;
    surface.mTransmission = surface.mSheet && hasMask(material) ? SHEET_TRANSMISSION : 0.0;
    surface.mLampLit = (material.mFlags & MATERIAL_NO_LAMPS) == 0u;

    // The corner normals back out of what the traversal carried — the interpolated one and the other
    // two corners' difference from the first — turned as `mNormal` was, so no vertex is fetched
    // twice. A mesh with no normals carried noughts, which lift nothing.
    const float side = turned ? -1.0 : 1.0;
    vec3 corners[3];
    corners[0] = (hit.mShading - hit.mSecondTurn * hit.mBary.x - hit.mThirdTurn * hit.mBary.y) * side;
    corners[1] = corners[0] + hit.mSecondTurn * side;
    corners[2] = corners[0] + hit.mThirdTurn * side;
    surface.mLift = smoothLift(hit.mEdges, corners, hit.mBary) * float(!surface.mSheet);

    // What a sphere-mapped sheet's footprint reads of the corners, taken while they stand (`sheetAt`), and
    // only for a material that wears one, as the sheet is.
    SheetSpan span = SheetSpan(false, 0.0);
    if (holdsTexture(material.mEnvironment))
        span = sheetSpanOf(corners);

    vec2 uv[3];
    triangleUvs(corner, uv);

    // Where the hit lands on the material's own sheet, which the albedo, the opacity and the
    // emissive map all read at. A terrain layer has a transform of its own and makes its own.
    TexturePoint point = texturePoint(uv, hit.mBary, material.mTextureTransform, cone, surface.mFootprint, detailed);

    // **A normal map, read through the tangents the mesh carries** (`MapFrame`).
    if (readsNormalMap(hit, material, detailed, normalMap))
    {
        const MapFrame frame = mapFrameOf(hit, normal);
        const vec3 tangent = frame.mTangent;
        const vec3 bitangent = frame.mBitangent;

        // **Shifted toward the eye by the map's height first**, where it carries one (`shiftToRelief`), in the
        // relief's frame and not the map's (`ReliefFrame`).
        if ((material.mFlags & MATERIAL_PARALLAX) != 0u)
        {
            const vec2 bounds = reliefBoundsOf(material.mRelief);
            const ReliefFrame relief
                = reliefFrameOf(uv, material.mTextureTransform, cone, surface.mGeometric, normal);
            const vec2 shown = shiftToRelief(point, hit, material, onSheet(relief, -direction), bounds, normalMap);
            if (HAS_RELIEF)
            {
                surface.mRelief = shown.x;
                surface.mReliefSite
                    = ReliefSite(material.mNormal, point.mAt, bounds, relief, reliefLevelOf(material.mNormal, point));
                surface.mReliefMarched = shown.y;
            }
        }

        const vec3 painted = sampleNormalMap(material.mNormal, point);
        lostSlopes += normalMapSlopes(material.mNormal, point);
        // Where the frame carries the normal nowhere, the plane stands in, where a normalised zero was a
        // NaN in every history that read it: a mesh with no normals carries noughts, and a file drawn
        // before its chain is made may hold a texel of (0.5, 0.5, 0.5), which a made map never does.
        const vec3 carried = tangent * painted.x + bitangent * painted.y + normal * painted.z;
        const vec3 mapped = dot(carried, carried) > 0.0 ? normalize(carried) : surface.mGeometric;

        surface.mNormal = facingRay(turned ? -mapped : mapped, surface.mSmooth, direction);
    }

    // **Ground summed from its stack** where the hit is a picture of ground near enough to be worth the
    // sharpness, or the chunk has no composite, and one fetch for everything else, an untextured surface
    // included: its diffuse is `TEXTURE_NEUTRAL`, whose one texel is white.
    //
    // **Near ground's bounce reads the composite**, which the layers' colours were baked into as the stack
    // sums them.
    const bool stacked = readsStack(material, detailed);
    vec3 albedo = vec3(0.0);

    // Asked once: each is a load through a buffer reference, and three branches below ask it. A
    // stack's gloss is its layers', and the composite's beside it is not read under the stack.
    const bool specularMap = HAS_MAPS && !stacked && holdsTexture(material.mSpecular);

    // What a stack sums to, as `groundcomposite.comp` sums it into a chunk's composite and gloss
    // (`GroundSum`), and beside it what only a hit reads: the tangent-space normals, each weighted as the
    // layer's albedo is — the layers' own where they have a map and straight up where not — and what their
    // maps lost.
    GroundSum ground = noGround();
    float spread = 0.0;
    vec3 painted = vec3(0.0);
    bool relief = false;

    if (stacked)
    {
        // Each layer is a tiling texture masked by its own grid of weights, and the stack sums to
        // one where the masks were built to — the same sum the rasterizer reaches by drawing the
        // layers over each other with additive blending and one pass apiece.
        const vec2 chunkUv = acrossTriangle(uv[0], uv[1], uv[2], hit.mBary);

        // The frame every layer's normal map shares (`layerFrameOf`), and the eye in the relief's frame of the
        // sheet every layer is laid on (`ReliefMaps`), which is all of it the layers' reads take.
        //
        // **Filled behind `HAS_MAPS` and not declared with it**: the optimizer the kernels are compared through
        // keeps arithmetic nothing reads, so a frame computed outside the branch would be in every vanilla
        // program and move its digest by a normalize.
        LayerFrame layers = LayerFrame(vec3(0.0), vec3(0.0));
        vec3 layerEye = vec3(0.0);
        if (readsNormalMaps(detailed, normalMap))
        {
            layers = layerFrameOf(normal);
            layerEye = onSheet(
                reliefFrameOf(uv, layerAt(material.mLayerOffset).mDiffuseTransform, cone, surface.mGeometric, normal),
                -direction);
        }

        // **The stack's relief marched once, through the heights its layers show summed** (`ReliefMaps`), and
        // every layer read where the march stood: the stack draws the sum of its layers' albedos, so the relief
        // it draws is the sum of their heights, and a layer with no height stands at the middle one. Behind
        // `HAS_RELIEF` and the chunk's own relief, so a stack with none shifts each layer as `terrain.frag` does.
        bool stackMarched = false;
        float stackToward = 0.0;
        if (readsNormalMaps(detailed, normalMap) && HAS_RELIEF && (material.mFlags & MATERIAL_PARALLAX) != 0u
            && hit.mRelief != RELIEF_UNMARCHED)
        {
            // Read back where the trace marched it, as a surface's is.
            stackMarched = true;
            stackToward = hit.mRelief;
        }
        else if (readsNormalMaps(detailed, normalMap) && HAS_RELIEF && (material.mFlags & MATERIAL_PARALLAX) != 0u)
        {
            ReliefMaps maps = ReliefMaps(0u, uvec4(NO_TEXTURE), vec4(0.0), 0.0);
            float total = 0.0;
            for (uint i = 0u; i < material.mLayerCount; ++i)
            {
                const GpuLayer layer = layerAt(material.mLayerOffset + i);
                const float showing = maskWeight(layer, chunkUv);
                if (showing <= 0.0)
                    continue;
                total += showing;
                const bool height = (layer.mFlags & LAYER_PARALLAX) != 0u && holdsTexture(layer.mNormal);
                if (height && maps.mCount < RELIEF_LAYERS)
                    takeReliefMap(maps, layer.mNormal, showing);
                else
                    maps.mFlat += showing;
            }

            if (maps.mCount > 0u && total > 0.0)
            {
                maps.mShares /= total;
                maps.mFlat /= total;

                // Every layer's sheet is the first's (`ReliefMaps`).
                const TexturePoint sheet = texturePoint(
                    uv, hit.mBary, layerAt(material.mLayerOffset).mDiffuseTransform, cone, surface.mFootprint, detailed);
                float height = 0.5 * maps.mFlat;
                [[unroll]] for (uint place = 0u; place < RELIEF_LAYERS; ++place)
                    if (place < maps.mCount)
                        height += maps.mShares[place] * sampleAt(maps.mSlots[place], sheet).a;

                vec2 bounds = reliefBoundsOf(material.mRelief);
                if (maps.mFlat > 0.0)
                    bounds = vec2(min(bounds.x, 0.5), max(bounds.y, 0.5));
                const vec2 shown = normalMap == NORMAL_MAP_STORED ? reliefShiftOf(height)
                                                                  : reliefToward(maps, bounds, sheet, layerEye, height);
                stackMarched = true;
                stackToward = shown.x;
                surface.mRelief = shown.x;

                surface.mReliefMarched = shown.y;
            }
        }

        for (uint i = 0u; i < material.mLayerCount; ++i)
        {
            const GpuLayer layer = layerAt(material.mLayerOffset + i);
            // **A layer the mask hides here is passed by**, its parallax, diffuse and normal fetches with
            // it: a select in their place cost the exteriors' trace 3 % at the median on a high-end NVIDIA
            // laptop GPU and their direct stage 2 to 6 %, the p99 higher with them, and the guild's
            // interior nothing, over three rounds each way of the default suite (2026-11-01).
            const float showing = maskWeight(layer, chunkUv);
            if (showing <= 0.0)
                continue;

            // Shifted as `terrain.frag` shifts the layer, before any read of it, by the height read
            // where the layer was.
            TexturePoint at = texturePoint(uv, hit.mBary, layer.mDiffuseTransform, cone, surface.mFootprint, detailed);
            const bool mapped = readsNormalMaps(detailed, normalMap) && holdsTexture(layer.mNormal);
            if (stackMarched)
                at.mAt += layerEye.xy * stackToward;
            else if (mapped && (layer.mFlags & LAYER_PARALLAX) != 0u)
                at.mAt += parallaxShift(layerEye, sampleAt(layer.mNormal, at).a);

            const bool authored = HAS_MAPS && layerAuthored(layer, sceneTexels());
            const vec4 read = sampleAt(layer.mDiffuse, at);
            const vec4 shown = layerTexel(read, authored);
            addLayer(ground, showing, shown, authored, HAS_MAPS);

            if (HAS_MAPS)
            {
                painted += showing * (mapped ? sampleNormalMap(layer.mNormal, at) : vec3(0.0, 0.0, 1.0));
                spread += mapped ? showing * normalMapSlopes(layer.mNormal, at) : 0.0;
                relief = relief || mapped;
            }
        }
        albedo = ground.mAlbedo;

        // **The layers' normals summed by their weights and then carried once**, through the layers' one
        // frame: summing before the frame is summing after it.
        if (HAS_MAPS && relief)
        {
            // **The frame made again past the stack in a scene with a relief to march**, about the
            // interpolated normal back out of the one the surface shows, which was turned and no more
            // (`mSmooth`): the same numbers to the bit, and six registers the stack's reads do not hold, where
            // the eye's stage peaks with a march in it (145 registers to 128 on a low-end AMD integrated GPU,
            // its trace 14 to 16% shorter under a sky). **Carried where no relief is marched**: made again
            // there, the bounce of a scene with maps and no relief ran 6.6 to 9.5% longer on the same card
            // (`docs/research/2026-11-13-amd-integrated-register-tiers.md`).
            vec3 along = normal;
            if (HAS_RELIEF)
            {
                along = turned ? -surface.mSmooth : surface.mSmooth;
                layers = layerFrameOf(along);
            }

            // The plane where the sum points nowhere, as for a single map above.
            const vec3 carried = layers.mTangent * painted.x + layers.mBitangent * painted.y + along * painted.z;
            const vec3 mapped = dot(carried, carried) > 0.0 ? normalize(carried) : surface.mGeometric;

            surface.mNormal = facingRay(turned ? -mapped : mapped, surface.mSmooth, direction);
        }

        // And what the layers' maps lost, weighted as their roughness is.
        lostSlopes += ground.mWeights > 0.0 ? spread / ground.mWeights : 0.0;
    }
    else
        albedo = sampleAt(material.mDiffuse, point).rgb;

    // **Fetched for every hit, and selected between without a branch.** A mesh that brought no colour holds
    // white, so the load answers neutrally rather than needing a case, and the three weights below are one or
    // nought (`MATERIAL_VERTEX_TINT` says why the mode does not survive the trip). Over half of Morrowind's
    // shapes and every piece of ground carry a colour, so a branch would be taken by most of the frame anyway.
    //
    // **A model is tinted by its colours' tint (`tintOf`) and the ground by its colours whole**: the ground's
    // are the level's painted shading and tint, which nothing traced stands in for.
    //
    // **Read here, past the stack and its maps, and not where the hit's other fetches are**: what is fetched
    // ahead of the stack is held in registers through every layer's reads, where a stage's registers peak, and
    // read ahead of it the colours held the eye's stage a tier of registers up in a scene with a relief
    // (`docs/research/2026-11-13-amd-integrated-register-tiers.md`).
    const TriangleColour colours = triangleColour(corner, hit.mBary);

    // **The rows read again past the stack, for what only the reads below take**: the material's tints and its
    // dark, emissive and sheet maps, and the mesh's second coordinates. A row is loaded where it is read, whole,
    // so read once ahead of the stack its every field stood in a register through each layer's reads, where a
    // stage's registers peak: fourteen of the material's alone, a wave of every stage on RADV
    // (`docs/research/2026-11-15-radv-wave-tiers.md`). What the code ahead of the stack read as well is the same
    // load, which the compiler makes once. Refused: the placement's row read again for its opacity, a register
    // more in the eye's stage. **Past the colours' mix as well**, through which the row's seventeen words stood
    // where it was read ahead of it (`docs/research/2026-12-03-resolve-order-registers.md`).
    const GpuMesh meshPast = meshAt(hit.mMesh);
    const GpuMaterial materialPast = materialAt(instance.mMaterial);
    const vec3 vertexColour = surface.mGround ? colours.mColour : colours.mTint;
    const float tinted = float((materialPast.mFlags & MATERIAL_VERTEX_TINT) != 0u);
    const float ambientTinted = float((materialPast.mFlags & MATERIAL_VERTEX_AMBIENT) != 0u);
    const float glowing = float((materialPast.mFlags & MATERIAL_VERTEX_GLOW) != 0u);

    surface.mEmissiveColour = mix(materialPast.mEmissiveColour, colours.mColour, glowing);

    // The vertex colour *replaces* the material's tint where the content asked for it, which is
    // what `glColorMaterial(GL_AMBIENT_AND_DIFFUSE)` does and what `getDiffuseColor` reads in the
    // game's own shader. Multiplying the two together would tint a surface twice.
    const vec3 tint = mix(materialPast.mDiffuseColour, vertexColour, tinted);
    surface.mAlbedo = albedo * tint;
    surface.mAmbientAlbedo = albedo * mix(materialPast.mAmbientColour, vertexColour, ambientTinted);

    // **A specular map says the diffuse was authored as a base colour**, which is why it was read above
    // with nothing divided out of it: glTF's metal and roughness, the base colour split between what a
    // metal reflects and what a dielectric scatters.
    //
    // **The tint is on the lobe as well as the base**, so the two are darkened and coloured alike.
    //
    // **Ground reflects as a dielectric, over the share of it that reflects at all** — a stack from its
    // layers, a flattened chunk from the gloss baked beside its composite — and the tint darkens it for the
    // same reason.
    if (HAS_MAPS && ground.mReflecting > 0.0)
    {
        const vec2 gloss = groundGloss(ground);
        surface.mSpecular = vec3(DIELECTRIC_F0 * gloss.x) * tint;
        surface.mRoughness = gloss.y;
    }
    else if (specularMap && surface.mGround)
    {
        const vec2 gloss = sampleAt(materialPast.mSpecular, point).rg;
        surface.mSpecular = vec3(DIELECTRIC_F0 * gloss.x) * tint;
        surface.mRoughness = gloss.y;
    }
    else if (specularMap)
    {
        // **A `_spec` map is a metalness, a perceptual roughness and an occlusion**, a classic one converted
        // with its diffuse on the host (`ConversionPass`). The occlusion is of the relief no ray meets, since a
        // ray stops at the mesh; what real geometry occludes the traced bounce and `ambientRayOf`'s ray already
        // find. The scattering in its alpha is not read: the BC1 maps most of the content ships cannot carry it.

        const vec4 painted = sampleAt(materialPast.mSpecular, point);
        const float metal = painted.x;
        surface.mSpecular = mix(vec3(DIELECTRIC_F0), albedo, metal) * tint;
        surface.mRoughness = painted.y;
        surface.mOcclusion = painted.z;
        surface.mAlbedo *= 1.0 - metal;
        surface.mAmbientAlbedo *= 1.0 - metal;
    }

    // **Widened by what the footprint averages away**, before anything reads the roughness: the lobe, the
    // energy it keeps and the cone a reflection leaves in.
    surface.mRoughness = widenedRoughness(surface.mRoughness, lostSlopes);

    // **Fetched again rather than kept from the albedo**, whose read keeps its colour alone: it is the
    // hottest sampler in the shader and an out-parameter there costs every opaque surface in the frame.
    // This is a fetch a pane of glass pays and nothing else does.
    const float opacity = surfaceOpacity(instance, materialPast);
    const bool seenThrough = isSeenThrough(opacity, materialPast);
    if (seenThrough)
        surface.mOpacity = sampledOpacity(opacity, materialPast, point);

    // **The dark map multiplies the whole of it**, colour and alpha. At the unit the content bound
    // it at, on whichever set that unit reads: the Sixth House banners read their second set and
    // the durzog its first. White where there is none, so no surface asks twice.
    const vec4 dark
        = darkAt(materialPast, instance.mMaterial, meshPast, corner, hit.mBary, point, cone, surface.mFootprint, detailed);
    surface.mAlbedo *= dark.rgb;
    surface.mAmbientAlbedo *= dark.rgb;

    // And the lobe, for the tint's reason: a dark map is light painted in. **Here and not past the laid maps**,
    // which read neither the lobe nor the opacity and through whose second point the dark map's four numbers stood.
    if (HAS_MAPS)
        surface.mSpecular *= dark.rgb;

    // The alpha only where an alpha is read at all: an opaque surface's is never written to the
    // frame, and the peel reads `mOpacity` as whether there is a layer to peel.
    if (seenThrough)
        surface.mOpacity *= dark.a;

    // **Then the detail and the decal maps, in `objects.frag`'s order** (`LaidMaps`): past the dark map, so a decal is
    // not darkened by it, and tinted as the texture is, since there the lighting multiplies both.
    if ((materialPast.mFlags & MATERIAL_MOD_MAPS) != 0u)
    {
        const LaidMaps laid
            = laidMapsAt(instance.mMaterial, meshPast, corner, hit.mBary, point, cone, surface.mFootprint, detailed);
        surface.mAlbedo = laidColour(surface.mAlbedo, tint, laid);
        surface.mAmbientAlbedo
            = laidColour(surface.mAmbientAlbedo, mix(materialPast.mAmbientColour, vertexColour, ambientTinted), laid);
    }

    // **A see-through surface glows by the share a blend in display values draws** (`displayBlendShare`), as
    // every reader weighs a layer's light by its alpha after: a Dunmer Lanterns Replacer glow card, bright
    // everywhere and faded by its alpha alone, stood out as a card where the rasterizer draws it barely there.
    // The colour's glow by the colour the albedo puts it at. **In the original's units**, which the eye sees at
    // `SHOWN_WHITE`'s (`seenGlowOf`) and a bounce carries at its own (`landingLightOf`).
    surface.mEmissiveColour *= displayBlendShare(surface.mAlbedo * surface.mEmissiveColour, surface.mOpacity);

    // At its own unit too: the draugrs' eye glow is bound on their second set.
    if (holdsTexture(materialPast.mEmissive))
    {
        const uint unit = (materialPast.mFlags >> MATERIAL_EMISSIVE_UNIT_SHIFT) & MATERIAL_UNIT_MASK;
        const vec3 glow = sampleAt(materialPast.mEmissive,
            pointAtUnit(unit, (materialPast.mFlags & MATERIAL_EMISSIVE_APART) != 0u,
                (materialPast.mFlags & MATERIAL_MOD_MAPS) != 0u, instance.mMaterial, point, meshPast, corner,
                hit.mBary, cone, surface.mFootprint, detailed))
                              .rgb;
        surface.mEmitted = glow * displayBlendShare(glow, surface.mOpacity);
    }

    // **Light of its own, or colour the light falls on**, as the player set the rasterizer's `preLightEnv`:
    // there it joins the diffuse colour past the dark map and before the lighting multiplies, so here it
    // joins the albedo at the sheet's own colour, held at one so a bounce returns no more than it met.
    // Its bump and gloss maps only where it has a sheet for them to change, which is the only place the content
    // binds them (`Rtx::Material::mBump`).
    SheetMaps sheetMaps = SheetMaps(vec2(0.0), vec3(1.0));
    if ((materialPast.mFlags & MATERIAL_MOD_MAPS) != 0u && holdsTexture(materialPast.mEnvironment))
        sheetMaps
            = sheetMapsAt(instance.mMaterial, meshPast, corner, hit.mBary, point, cone, surface.mFootprint, detailed);
    const vec3 sheet = sheetAt(materialPast, span, surface.mNormal, direction, cone, surface.mFootprint, sheetMaps);
    const bool lit = frame.mLitEnvironmentMaps != 0u;
    surface.mSheetAdded = lit ? vec3(0.0) : sheet;
    surface.mAlbedo = lit ? min(surface.mAlbedo + sheet, vec3(1.0)) : surface.mAlbedo;
    surface.mAmbientAlbedo = lit ? min(surface.mAmbientAlbedo + sheet, vec3(1.0)) : surface.mAmbientAlbedo;

    return surface;
}

/// The same numbers off a surface already resolved, where the stage resolves it for its own shading.
PlacedHit placedHitOf(Surface surface)
{
    return PlacedHit(surface.mHit, surface.mPosition, surface.mRounding, surface.mFootprint, surface.mDistance);
}

#endif
