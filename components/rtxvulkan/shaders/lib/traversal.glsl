#ifndef OPENMW_COMPONENTS_RTXVULKAN_SHADERS_LIB_TRAVERSAL_GLSL
#define OPENMW_COMPONENTS_RTXVULKAN_SHADERS_LIB_TRAVERSAL_GLSL

// Traversal, and what a ray found resolved down to the inputs shading needs.
//
// **No light here.** That is what lets water shade by tracing again: a reflection's hit is resolved by this
// same `resolveAsked` and shaded as a solid (`solidLightOf`), and neither calls back into water — which a
// walk with no recursion could not survive.

// A candidate's corners come out of the query itself, which the candidate test builds its plane
// from in the loop, where a vertex fetch would be a table read for every triangle the ray meets.
#extension GL_EXT_ray_tracing_position_fetch : require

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
#include "random.glsl"
#include "share.glsl"
#include "texturing.glsl"
#include "variants.glsl"

/// The shortest distance to a light worth a ray, in world units: a light nearer the point than this
/// is one nothing can stand between. **Not where a ray starts**, which is `leaveSurface`'s.
const float SHADOW_BIAS = 1.0;

/// How many units in the last place past a hit an eye's ray carries on from, where it carries on along the
/// same line (`alongPast`).
const uint CONTINUATION_ULPS = 64u;

/// Where a ray carries on from along the line it met `distance` along: just past it, by
/// `CONTINUATION_ULPS`.
float alongPast(float distance)
{
    return uintBitsToFloat(floatBitsToUint(distance) + CONTINUATION_ULPS);
}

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

/// Whether a material is meant to be seen through everywhere, rather than in the holes of a mask.
bool isTranslucent(GpuMaterial material)
{
    return (material.mFlags & MATERIAL_TRANSLUCENT) != 0u;
}

/// Whether a material is a blended mask, whose texels under the cut the eye meets by their alpha —
/// `MATERIAL_SOFT_EDGE`, the host's `Material::isSoftEdged`.
bool isSoftEdged(GpuMaterial material)
{
    return (material.mFlags & MATERIAL_SOFT_EDGE) != 0u;
}

/// What a texel of `material` is cut at, for a ray whose dither is `dither`: the material's own reference,
/// or on a soft edge one drawn under `ALPHA_BLEND_CUTOFF`, no lower than its floor.
///
/// **The eye meets a soft texel under the cut with a chance of its alpha**, stochastic transparency
/// (Enderton et al. 2010): a reference drawn uniformly below the cut, which a texel of alpha `a` under it
/// passes with a chance of `a`, and one at or over it always. Never one under the floor, where the blend
/// draws nothing or the content's own test discards.
///
/// **Drawn again each frame, not fixed to the surface**, so a pixel's coverage at dense foliage is a mean
/// that only the upscaler's history takes, and a moving frame, which keeps less of it, is noisier than its
/// frames averaged.
///
/// @param dither in `[0, 1)` for the eye's own candidates, drawn a pixel, a frame and a triangle
///        apart so two soft layers are met apart; one for every other ray, which keeps the cut.
float cutAt(GpuMaterial material, float dither)
{
    return isSoftEdged(material) ? clamp(dither, material.mAlphaReference, ALPHA_BLEND_CUTOFF)
                                 : material.mAlphaReference;
}

/// Which sides of `GpuMaterial::mAlphaReference` a texel passes on.
uint alphaPassesOf(GpuMaterial material)
{
    return (material.mFlags >> MATERIAL_ALPHA_PASSES_SHIFT) & ALPHA_PASSES_ALL;
}

/// Whether a material carries a mask a ray is tested against: a test some texel can fail. A textured pane
/// carries one too, `ALPHA_PANE_CUTOFF`: a texel its blend draws as nothing is a hole to every ray.
bool hasMask(GpuMaterial material)
{
    return alphaPassesOf(material) != ALPHA_PASSES_ALL;
}

/// Whether a material is a medium the ray goes through rather than a surface it can stop on.
bool isMedium(GpuMaterial material)
{
    return (material.mFlags & MATERIAL_MEDIUM) != 0u;
}

/// How much of a surface is there, before its texture is read.
///
/// **The material's own alpha and the placement's fade**, which are two different facts: every placement of
/// a model shares its material, and a fade belongs to one actor.
float surfaceOpacity(GpuInstance instance, GpuMaterial material)
{
    return instance.mOpacity * material.mOpacity;
}

/// Which faces traversal shows a ray, from whether the ray draws the picture.
///
/// **A ray that draws shows what the rasterizer shows.** OpenMW draws the world with `GL_CULL_FACE` on, so
/// the content states which face of a surface is there, and a ray standing in for that pass states it the
/// same way. A bounce, which carries light, meets a surface from either side instead: a wall met from
/// behind that stopped nothing would leak the light behind it.
uint facingFor(bool draws)
{
    return draws ? gl_RayFlagsCullBackFacingTrianglesEXT : gl_RayFlagsNoneEXT;
}

/// Whether what is behind a surface of this opacity is meant to show through it.
bool isSeenThrough(float opacity)
{
    return opacity < 1.0;
}

/// Whether what is behind a placement of `material` may show through it, before its texture is read: a fade
/// or the material's own alpha below one, or a pane whose texture says how much of it is there.
///
/// @param opacity `surfaceOpacity` of the placement, made once by the caller.
bool isSeenThrough(float opacity, GpuMaterial material)
{
    return isSeenThrough(opacity) || isTranslucent(material);
}

/// How much of a see-through surface is there, where a ray met it.
///
/// **The texture's alpha over the two `surfaceOpacity` carries**, as a blend does: the texture says where a
/// stained pane's lead is, the material how much glass there is, and the placement how much of the whole the
/// game is showing.
///
/// **One function, so that one surface cannot be hazed two ways**: what a shadow ray let past and what the
/// eye covered are the same number seen from either side, and stay so only while it is worked out in one
/// place.
///
/// @param opacity what `surfaceOpacity` gave for this hit, made once by the caller.
/// @param painted the texture's own alpha where the ray met it.
float sampledOpacity(float opacity, float painted)
{
    return clamp(painted * opacity, 0.0, 1.0);
}

/// The same, for a caller that wants nothing of the texel but this. `gatherAlong` wants its colour beside
/// it, and `candidateStops` its alpha against the cutoff.
///
/// @param point where the hit lands on the material's own texture, made once by the caller.
float sampledOpacity(float opacity, GpuMaterial material, TexturePoint point)
{
    return sampledOpacity(opacity, sampleDiffuse(material.mDiffuse, point).a);
}

/// What a see-through candidate keeps from a ray, as the term an order-free sum carries: the logarithm of
/// what it lets past, so that the product of the surfaces is the sum of the terms.
///
/// **Clamped at twenty-four binary orders**, which is a surface nothing measurable gets through and the
/// finest step an eight-bit alpha can name, so that an opaque texel is a large finite term and not an
/// infinity the sum could not hold.
uint blockedBy(float opacity)
{
    return sharePart(-log2(max(1.0 - opacity, exp2(-24.0))));
}

/// What a sum of `blockedBy` terms lets through.
float throughBlocked(uint blocked)
{
    return exp2(-shareTotal(blocked));
}

/// Where on its material's texture a candidate was crossed, at the level `coneWidth` resolves: what the
/// cutout test reads its alpha through and a medium's crossing its texel.
///
/// @param detailed whether the candidate is read along its footprint, as `texturePoint` says.
TexturePoint candidatePoint(
    uvec3 corners, GpuMaterial material, vec2 bary, SurfaceCone cone, float coneWidth, bool detailed)
{
    vec2 uv[3];
    triangleUvs(corners, uv);
    return texturePoint(uv, bary, material.mTextureTransform, cone, coneWidth, detailed);
}

/// Where a map bound at `unit` reads the hit, as `objects.vert` reads each map's coordinates through its own unit's
/// matrix: at the diffuse's own `point` where it reads the first set and its unit is not `apart` from the diffuse's
/// (`MAP_UNITS_APART_SHIFT`), as nearly every map does; elsewhere on the set the mesh says that unit reads
/// (`GpuMesh::mUnitSets`), through its unit's transform in the material's row of them (`GpuMaterialMaps::mTransforms`),
/// off the material at `row` where `readsRow` says it has one (`MATERIAL_MOD_MAPS`).
///
/// **That row read past the choice of point, and the diffuse's transform never**: a material whose maps are read
/// through it past the diffuse's point has a row that holds it. A value read ahead of the choice stays live across every
/// map's read, which took the mapped stages a register step over on both vendors.
TexturePoint pointAtUnit(uint unit, bool apart, bool readsRow, uint row, TexturePoint point, GpuMesh mesh,
    uvec3 corner, vec2 bary, SurfaceCone cone, float coneWidth, bool detailed)
{
    const uint set = setOfUnit(mesh, unit);
    if (set == 0u && !apart)
        return point;

    const uint transforms = readsRow ? materialMapsAt(row).mTransforms : UNIT_TRANSFORMS_NONE;
    vec2 uv[3];
    triangleUvs(mesh, set, corner, uv);
    return texturePoint(uv, bary, unitTransformAt(transforms, unit), cone, coneWidth, detailed);
}

/// What `map` paints where a ray crosses the hit, read at `unit` of the maps' row `maps` of the material at `row`
/// (`pointAtUnit`), or `absent` where it holds none: the value that changes nothing in the place it is laid in, so no
/// surface asks twice.
vec4 mapAt(uint map, uint unit, GpuMaterialMaps maps, uint row, vec4 absent, GpuMesh mesh, uvec3 corner, vec2 bary,
    TexturePoint point, SurfaceCone cone, float coneWidth, bool detailed)
{
    if (!holdsTexture(map))
        return absent;
    const bool apart = ((maps.mUnits >> (MAP_UNITS_APART_SHIFT + unit)) & 1u) != 0u;
    return sampleDiffuse(
        map, pointAtUnit(unit, apart, true, row, point, mesh, corner, bary, cone, coneWidth, detailed));
}

/// The unit one of the four maps of `GpuMaterialMaps::mUnits` is bound at, by its `MAP_UNIT_*_SHIFT`.
uint mapUnitOf(GpuMaterialMaps maps, uint shift)
{
    return (maps.mUnits >> shift) & MATERIAL_UNIT_MASK;
}

/// What the dark map paints where a ray crosses `material`, at the unit the content bound it at, and white
/// where it holds none: what the diffuse is multiplied by, colour and alpha, which is where `objects.frag`
/// puts it.
vec4 darkAt(GpuMaterial material, uint row, GpuMesh mesh, uvec3 corner, vec2 bary, TexturePoint point,
    SurfaceCone cone, float coneWidth, bool detailed)
{
    if (!holdsTexture(material.mDark))
        return vec4(1.0);

    const uint unit = (material.mFlags >> MATERIAL_DARK_UNIT_SHIFT) & MATERIAL_UNIT_MASK;
    return sampleDiffuse(material.mDark,
        pointAtUnit(unit, (material.mFlags & MATERIAL_DARK_APART) != 0u, (material.mFlags & MATERIAL_MOD_MAPS) != 0u,
            row, point, mesh, corner, bary, cone, coneWidth, detailed));
}

/// What the detail and the decal maps lay into a surface's colour, in `objects.frag`'s order past the dark map:
/// the colour times `mDetail`, which is twice the detail map in display encoding — decoded, the map over its grey
/// (`DETAIL_GREY`) — and then `mDecal`'s colour laid over that by `mLaid`, its alpha and the surface's own. Neutral
/// where a surface has neither: one, and nothing laid.
///
/// **Read only where the material wears a mod's maps**, by the caller's branch on `MATERIAL_MOD_MAPS`. The neutral
/// does not fold away on its own, since a mix by nought keeps the other side's infinities and the pinned arithmetic
/// may not drop them.
struct LaidMaps
{
    vec3 mDetail;
    vec3 mDecal;
    float mLaid;
};

/// @param row the material's index, where its maps row stands (`materialMapsAt`).
LaidMaps laidMapsAt(uint row, GpuMesh mesh, uvec3 corner, vec2 bary, TexturePoint point,
    SurfaceCone cone, float coneWidth, bool detailed)
{
    const GpuMaterialMaps maps = materialMapsAt(row);
    const vec3 detail = mapAt(maps.mDetail, mapUnitOf(maps, MAP_UNIT_DETAIL_SHIFT), maps, row, vec4(DETAIL_GREY), mesh,
        corner, bary, point, cone, coneWidth, detailed)
                            .rgb;
    const vec4 decal = mapAt(maps.mDecal, mapUnitOf(maps, MAP_UNIT_DECAL_SHIFT), maps, row, vec4(0.0), mesh, corner,
        bary, point, cone, coneWidth, detailed);
    // **The material's own alpha read again here and not handed in from the caller's row**, which a decal is laid
    // by as `objects.frag` lays it by `diffuseColor.a`: a use of the caller's field moved where the optimizer loads
    // the row's fields for every hit, a mod's maps or not, and so how the driver scheduled every other scene's
    // kernels.
    const float opacity = materialAt(row).mOpacity;
    return LaidMaps(detail / DETAIL_GREY, decal.rgb, decal.a * opacity);
}

/// `colour` with the maps laid in, the decal tinted by `tint` as the colour it is laid over was.
vec3 laidColour(vec3 colour, vec3 tint, LaidMaps maps)
{
    return mix(colour * maps.mDetail, maps.mDecal * tint, maps.mLaid);
}

/// What a bump and a gloss map do to a sphere-mapped sheet, which `objects.frag` reads beside an environment map
/// alone: the bump map's red and green through its matrix move where the sheet is read by `mShift`, and `mScale`
/// is its blue through the luma, which dims the sheet, times the gloss map. Neutral where there is neither:
/// nothing moved and one.
struct SheetMaps
{
    vec2 mShift;
    vec3 mScale;
};

/// The sheet's maps where a ray crosses the hit, each at the unit the content bound it at.
///
/// **The luma decoded as a colour is**: `objects.frag` dims the sheet's display value by it, and a product of
/// display values decodes to the product of what each decodes to, as the sheet's own tint is read.
///
/// @param row the material's index, where its maps row stands (`materialMapsAt`).
SheetMaps sheetMapsAt(uint row, GpuMesh mesh, uvec3 corner, vec2 bary, TexturePoint point, SurfaceCone cone,
    float coneWidth, bool detailed)
{
    const GpuMaterialMaps maps = materialMapsAt(row);
    const vec4 bump = mapAt(maps.mBump, mapUnitOf(maps, MAP_UNIT_BUMP_SHIFT), maps, row, vec4(0.0), mesh, corner, bary,
        point, cone, coneWidth, detailed);
    const vec3 gloss = mapAt(maps.mGloss, mapUnitOf(maps, MAP_UNIT_GLOSS_SHIFT), maps, row, vec4(1.0), mesh, corner,
        bary, point, cone, coneWidth, detailed)
                           .rgb;
    const vec2 shift = vec2(dot(bump.rg, maps.mBumpMatrix.xy), dot(bump.rg, maps.mBumpMatrix.zw));
    const float luma = holdsTexture(maps.mBump)
        ? decodeSrgb(clamp(bump.b * maps.mBumpLuma.x + maps.mBumpLuma.y, 0.0, 1.0))
        : 1.0;
    return SheetMaps(shift, gloss * luma);
}

/// **A sphere-mapped sheet, added past the albedo and indexed by where the eye is**, in the original's units, where
/// one is what a fully lit surface reached, and nothing where `material` holds none.
///
/// @param span what the triangle's vertex normals spread over (`sheetSpanOf`), taken where the caller held
///        them and not fetched again here: a second fetch inside the surface's resolve held the bounce and
///        the landing a wave short on AMD's Windows driver (`docs/research/2026-11-09-sheet-span.md`).
/// @param shading the normal the surface shows the ray, in world space and unit.
/// @param maps what the material's bump and gloss maps do to it (`sheetMapsAt`), read only where the material wears
///        them (`MATERIAL_MOD_MAPS`).
vec3 sheetAt(GpuMaterial material, SheetSpan span, vec3 shading, vec3 direction, SurfaceCone cone, float coneWidth,
    SheetMaps maps)
{
    if (!holdsTexture(material.mEnvironment))
        return vec3(0.0);

    // The eye space is OpenGL's, looking down its own -Z.
    const vec3 right = frame.mUnitRight;
    const vec3 up = frame.mUnitUp;
    const vec3 forward = frame.mEyes.mWorld.mBasis.mForward;
    const vec3 viewEye = vec3(dot(direction, right), dot(direction, up), -dot(direction, forward));
    const vec3 normalEye = vec3(dot(shading, right), dot(shading, up), -dot(shading, forward));

    // **Its own footprint and not the surface's**, which `spherePoint` says at length: a sheet
    // indexed by the reflection is not read at the level the mesh's coordinates ask for.
    TexturePoint sheet = spherePoint(span, normalEye, viewEye, cone, coneWidth);
    vec3 colour = material.mEnvironmentColour;
    if ((material.mFlags & MATERIAL_MOD_MAPS) != 0u)
    {
        sheet.mAt += maps.mShift;
        colour *= maps.mScale;
    }
    return sampleDiffuse(material.mEnvironment, sheet).rgb * colour;
}

/// A triangle a ray query met, before anything decides whether it stops the ray: which instance row
/// and primitive, where on the triangle, and how far along the ray.
struct Candidate
{
    uint mInstance;
    uint mPrimitive;
    vec2 mBary;
    float mAt;
};

/// Reads the candidate `query` stands at into a new `candidate`: the one statement of the read, and
/// a macro because a `rayQueryEXT` cannot be a parameter.
#define RTX_READ_CANDIDATE(query, candidate)                                                                \
    Candidate candidate;                                                                                    \
    candidate.mInstance = rayQueryGetIntersectionInstanceCustomIndexEXT(query, false);                      \
    candidate.mPrimitive = rayQueryGetIntersectionPrimitiveIndexEXT(query, false);                          \
    candidate.mBary = rayQueryGetIntersectionBarycentricsEXT(query, false);                                 \
    candidate.mAt = rayQueryGetIntersectionTEXT(query, false);

/// Reads the world edges of the triangle `query`'s candidate stands on into `edges`: its corners in
/// the object's space, carried into the world. **Apart from the candidate**, since only a read
/// through a cone needs them, and a shadow ray has none.
#define RTX_READ_CANDIDATE_EDGES(query, edges)                                                              \
    {                                                                                                       \
        vec3 corners[3];                                                                                    \
        rayQueryGetIntersectionTriangleVertexPositionsEXT(query, false, corners);                           \
        edges = triangleEdges(corners, rayQueryGetIntersectionObjectToWorldEXT(query, false));              \
    }

/// How a ray meets a surface it could see through — a pane, a fading actor, a material's own alpha: one of
/// three rules.
///
/// **Walked past, keeping what it let through**: a ray toward a light, whose answer is a product the order
/// does not change, and an asker of where the picture ends.
const uint MEET_WALK_PAST = 0u;

/// **Met as often as it is there**, and passed otherwise: every ray that commits a hit and shades it —
/// a bounce, a reflection, a refraction. Met every time, a pane the eye sees
/// through stood solid in each of them; met by chance, their mean is the blend the eye draws.
const uint MEET_BY_CHANCE = 1u;

/// **Met as any solid is**: by the eye's rays, whose kernel peels it and composites the layers
/// itself (`visibility.comp`), and by a falling drop's shelter ray, since glass keeps rain off as a
/// roof does.
const uint MEET_AS_SOLID = 2u;

/// A key a ray draws from, made of the ray itself: where it leaves and which way, so two rays a
/// pixel apart or a frame apart draw apart without a pixel's key handed down every traversal.
uint rayKeyOf(vec3 origin, vec3 direction)
{
    const uvec3 from = floatBitsToUint(origin);
    const uvec3 along = floatBitsToUint(direction);
    uint key = 0u;
    for (uint word = 0u; word < 6u; ++word)
    {
        key ^= word < 3u ? from[word] : along[word - 3u];
        key *= 0x9E3779B1u;
        key ^= key >> 15u;
    }
    return key;
}

/// Whether a candidate hit stops the ray, and what it lets past where it does not.
///
/// **One load of the instance and its material, and not three questions asked in turn**: whether a candidate
/// is see-through, what it lets past and whether it landed in a hole are one decision about one surface.
///
/// @param edges the triangle's world edges, `RTX_READ_CANDIDATE_EDGES`, or none for a ray with no
///        cone, whose every read takes the finest level whatever the triangle is (`coneBaseOf`).
/// @param blocked raised by what a see-through candidate kept, in `blockedBy`'s terms. Untouched
///        otherwise.
/// @param meet how a see-through candidate is met — `MEET_WALK_PAST`, `MEET_BY_CHANCE` or
///        `MEET_AS_SOLID`.
/// @param detailed whether the ray draws the picture, so its cutout is read along the footprint the
///        surface it cuts is read along — `texturePoint`.
/// @param dither the eye's draw for a soft edge (`cutAt`), and one for every other ray.
/// @param rayKey the ray's own key, `rayKeyOf`, which `MEET_BY_CHANCE` draws from. Unread otherwise.
/// @param seenThrough whether what is behind the candidate may show through it, `isSeenThrough`: a layer of the
///        eye's peel where it stops a ray met as a solid (`queryLayers`).
bool candidateStops(Candidate candidate, TriangleEdges edges, vec3 direction, float coneWidth, uint meet,
    bool detailed, float dither, uint rayKey, inout uint blocked, out bool seenThrough)
{
    const GpuInstance instance = instanceAt(candidate.mInstance);
    const GpuMaterial material = materialAt(instance.mMaterial);

    const float opacity = surfaceOpacity(instance, material);
    seenThrough = isSeenThrough(opacity, material);
    const bool walkPast = meet == MEET_WALK_PAST && seenThrough;
    const bool byChance = meet == MEET_BY_CHANCE && seenThrough;

    // **Nothing stops on a medium, whatever the ray was asking.** A surface that is nowhere opaque is not a
    // surface: the eye walks through a cloud and commits the mountain behind it, and a bounce does the
    // same. What the cloud looks like is `mediumAlong`'s answer and not a hit's.
    //
    // **Before the mask test and before any texture is read**, because a ray that is not keeping what it
    // passed through has nothing to read one for.
    if (!walkPast && isMedium(material))
        return false;

    // **A medium reaches a ray by `MASK_MEDIUM`, and its class is asked here.** The structure's mask
    // carries the medium bit alone (`InstanceRecord::mMask` says why), so the class test the mask made for
    // every other surface is this one. The one ray that walks past a medium and keeps what it let through
    // is `passageAsk`'s, which casts with the camera's `solidMask`.
    if (walkPast && isMedium(material) && (instance.mClass & solidMask(frame.mRayMask)) == 0u)
        return false;

    // **Met and not tested where there is nothing to test.** A material with no mask arrives here because
    // forcing an instance non-opaque says nothing about its material: an untextured pane is forced for its
    // own alpha, and an actor for the fade its placement carries. Neither promises a mask.
    //
    // **The material and not the placement.** An actor being faded keeps every hole in its mask, because a
    // fade is not a hole.
    if (!walkPast && !byChance && !hasMask(material))
        return true;

    const TexturePoint point = candidatePoint(triangleCorners(meshAt(instance.mMesh), candidate.mPrimitive), material,
        candidate.mBary, surfaceConeAt(edges, direction), coneWidth, detailed);

    // **The diffuse's alpha alone, for the cut and for a see-through hit's coverage**, where `objects.frag`
    // multiplies the dark map's in before `alphaTest` and `resolve` multiplies it into what the eye sees of the
    // hit. A dark map whose alpha falls below solid stands on one material of every content measured, a glow sheet,
    // and its read held 16 registers in every stage that walks past a pane
    // (`docs/research/2026-11-19-one-kernel-registers.md`): what it changes is how much that sheet lets past.
    const float painted = sampleDiffuse(material.mDiffuse, point).a;

    // **Tested as the rasterizer tests it**, with the alpha raised by a quarter a level the read stands
    // below the finest (`alpha.glsl`'s `coveragePreservingAlphaScale`, on by default): a box filter's level
    // holds the mean of its texels' alpha, and a mean of opaque leaves and holes falls under the reference,
    // so a canopy thinned with distance and the trace's far foliage was thinner than the rasterizer's.
    const float covering = isSoftEdged(material) ? 1.0 : 1.0 + 0.25 * max(coneLod(material.mDiffuse, point), 0.0);
    const bool there = alphaPasses(alphaPassesOf(material), painted * covering, cutAt(material, dither));

    // **A hole is a hole to the ray that walks past as well.** A placement the game is fading makes its
    // cutout see-through, and the eye still passes a texel the test cuts before it peels what is left — so
    // a shadow ray charged by that texel was a shadow of nothing the eye sees. A pane with no mask passes
    // on every side.
    if (walkPast)
    {
        blocked = addShare(blocked, blockedBy(there ? sampledOpacity(opacity, painted) : 0.0));
        return false;
    }

    // **Met as often as it is there**, one draw a ray and a triangle, so the mean of what the rays
    // find behind a pane is the blend the eye draws over it. By the placement's key and not its slot, which
    // follows the order the placements arrived in (`INSTANCE_KEY_BITS`).
    if (byChance)
    {
        uint draws = randomSeed(rayKey + SEED_SEE_THROUGH + placementKeyOf(instance) * 0x9E3779B9u
            + candidate.mPrimitive * 0x85EBCA6Bu);
        return there && randomNext(draws) < sampledOpacity(opacity, painted);
    }

    return there;
}

/// The eye's draw for a soft edge (`cutAt`), a pixel, a frame and a triangle apart: one where the
/// frame does not dither, which cuts every soft edge at its middle. By the placement's key and not its slot
/// (`INSTANCE_KEY_BITS`).
float softEdgeDither(uint key, Candidate candidate)
{
    if (frame.mSoftEdgeDither == 0u)
        return 1.0;

    uint draws = randomSeed(
        key + placementKeyOf(instanceAt(candidate.mInstance)) * 0x9E3779B9u + candidate.mPrimitive * 0x85EBCA6Bu);
    return randomNext(draws);
}

/// One traversal, of any kind this file asks for — `passageAsk`, `surfaceWithin` and `traceAsk` — as a
/// request: the flags, mask and limits `rayQueryInitializeEXT` takes, and how its candidate loop meets a
/// surface (`candidateStops`).
struct SceneQuery
{
    vec3 mFrom;
    float mTmin;
    vec3 mAlong;
    float mTmax;
    uint mFlags;
    uint mMask;
    uint mMeet;
    uint mDetailed;
    float mConeWidth;
    float mConeSpread;

    /// One where a soft edge is cut at the eye's draw (`softEdgeDither`) and not at its middle: the
    /// eye's own rays, which the pixel's draw dithers a frame at a time. `mDitherKey` is the pixel's
    /// key with `SEED_SOFT_EDGE`.
    uint mDithered;
    uint mDitherKey;
};

/// What a traversal committed, before anything is read off it: whether it committed at all, where,
/// what a ray that walked past let through, and the geometry `committedHit` takes.
struct SceneAnswer
{
    uint mCommitted;
    float mDistance;
    uint mBlocked;
    uint mInstance;
    uint mPrimitive;
    vec2 mBary;

    /// The committed instance's material kind, `KIND_WATER` and the rest: the shader-table offset
    /// `SceneAcceleration::placeRow` writes, read back.
    uint mKind;
};

/// What a step that asked no ray is handed in place of an answer: nothing committed, and nothing
/// walked past.
SceneAnswer unansweredScene()
{
    return SceneAnswer(0u, 0.0, 0u, 0u, 0u, vec2(0.0), 0u);
}

/// **The one traversal loop**, which every query in this file runs through: AMD's Windows compiler writes a
/// whole software traversal at every site that drives one, and a stage that held fifty of them did not
/// compile in 52 GB (`docs/research/2026-10-19-amd-windows-trace-compile-memory.md`).
///
/// **The candidate loop runs to completion.** It confirms every hit that lands on the material rather than in
/// one of its holes and, where the request asks, walks past a translucent one keeping what it let through
/// (`candidateStops`). The cone at a candidate decides how much of the mask one pixel is looking at; a ray
/// that carries none (every shadow ray) reads the finest level.
///
/// **The committed triangle's corners are not read here** but off the scene's own vertices (`committedHit`):
/// AMD's Windows driver fetches a committed triangle's corners wrong.
SceneAnswer queryScene(SceneQuery asked)
{
    rayQueryEXT query;
    rayQueryInitializeEXT(query, sceneTop, asked.mFlags, asked.mMask, asked.mFrom, asked.mTmin, asked.mAlong, asked.mTmax);

    const uint rayKey = asked.mMeet == MEET_BY_CHANCE
        ? rayKeyOf(rayQueryGetWorldRayOriginEXT(query), rayQueryGetWorldRayDirectionEXT(query))
        : 0u;

    uint blocked = 0u;
    while (rayQueryProceedEXT(query))
    {
        if (rayQueryGetIntersectionTypeEXT(query, false) != gl_RayQueryCandidateIntersectionTriangleEXT)
            continue;

        RTX_READ_CANDIDATE(query, candidate)
        const float coneWidth = asked.mConeWidth + asked.mConeSpread * candidate.mAt;

        // **A branch, measured**: a shadow ray has no cone and reads no edges.
        TriangleEdges edges = TriangleEdges(vec3(0.0), vec3(0.0));
        if (coneWidth > 0.0)
            RTX_READ_CANDIDATE_EDGES(query, edges)
        const float dither = asked.mDithered != 0u ? softEdgeDither(asked.mDitherKey, candidate) : 1.0;
        bool seenThrough;
        if (candidateStops(candidate, edges, asked.mAlong, coneWidth, asked.mMeet, asked.mDetailed != 0u, dither,
                rayKey, blocked, seenThrough))
            rayQueryConfirmIntersectionEXT(query);
    }

    SceneAnswer answer = unansweredScene();
    answer.mDistance = asked.mTmax;
    answer.mBlocked = blocked;
    if (rayQueryGetIntersectionTypeEXT(query, true) != gl_RayQueryCommittedIntersectionNoneEXT)
    {
        answer.mCommitted = 1u;
        answer.mDistance = rayQueryGetIntersectionTEXT(query, true);
        answer.mInstance = rayQueryGetIntersectionInstanceCustomIndexEXT(query, true);
        answer.mPrimitive = rayQueryGetIntersectionPrimitiveIndexEXT(query, true);
        answer.mBary = rayQueryGetIntersectionBarycentricsEXT(query, true);
        answer.mKind = rayQueryGetIntersectionInstanceShaderBindingTableRecordOffsetEXT(query, true);
    }
    return answer;
}

/// How many see-through layers one traversal of the eye's peel keeps ahead (`queryLayers`), the nearest first:
/// **four**. At a crystal's cluster, four to ten layers on a third of its pixels, two gave the handheld back a quarter
/// of what eight did and four four-fifths; eight cost a room of one layer a pixel 0.9 ms of the handheld's trace, and
/// four 0.2 ms (`docs/research/2026-11-30-panes-and-paint-bench.md`).
const uint LAYERS_KEPT = 4u;

/// Where a slot of `Layers` stands that holds no layer: past every distance a ray reaches.
const float LAYER_NONE_AT = 3.40282347e38;

/// The instance word of a layer kept, the instance's custom index under its kind (`SceneAnswer::mKind`): the
/// custom index is 24 bits wide in every API.
const uint LAYER_KIND_SHIFT = 24u;

/// What one traversal found along the eye's ray from where the peel stands (`queryLayers`), nearest first: the
/// see-through layers it kept and what it ended on, as many as `mCount` holds, which the peel takes one a turn
/// (`nextLayer`).
///
/// **Gribble et al.'s multi-hit traversal** ("Multi-Hit Ray Traversal", JCGT 2014), in a ray query's candidate
/// loop: a peel that cast a ray a layer walked the tree from its root for each, and met every layer behind the one
/// it answered again.
struct Layers
{
    /// Each layer's distance along the ray, and its hit: the instance's custom index under its kind
    /// (`LAYER_KIND_SHIFT`), the triangle, and the barycentrics' bits.
    float mAt[LAYERS_KEPT + 1u];
    uvec4 mHit[LAYERS_KEPT + 1u];

    uint mCount;

    /// The ray meets nothing past the last of them, so the peel ends on a miss and casts no ray to learn so.
    bool mMissesPast;
};

/// Nothing found yet: the next layer is a traversal's to find.
Layers noLayers()
{
    Layers layers;
    [[unroll]] for (uint slot = 0u; slot <= LAYERS_KEPT; ++slot)
    {
        layers.mAt[slot] = LAYER_NONE_AT;
        layers.mHit[slot] = uvec4(0u);
    }
    layers.mCount = 0u;
    layers.mMissesPast = false;
    return layers;
}

/// The nearest layer off `layers`, the rest moved up a slot: shifted and not indexed, so the queue stays in
/// registers.
void dropNearestLayer(inout Layers layers)
{
    [[unroll]] for (uint slot = 0u; slot < LAYERS_KEPT; ++slot)
    {
        layers.mAt[slot] = layers.mAt[slot + 1u];
        layers.mHit[slot] = layers.mHit[slot + 1u];
    }
    layers.mAt[LAYERS_KEPT] = LAYER_NONE_AT;
    --layers.mCount;
}

/// **The eye's traversal of its peel**, `asked` met as a solid (`MEET_AS_SOLID`) as `queryScene` meets it, and
/// answered with the `LAYERS_KEPT` nearest see-through layers it met in front of what it committed, and that.
///
/// **Kept sorted as they arrive, and the farthest of a full queue confirmed**, so the traversal culls what stands
/// behind it as the any-hit of Gribble et al.'s multi-hit narrows the ray's interval; a solid is confirmed as
/// `queryScene` confirms it. The farthest let go of a full queue was not the last confirmed where a nearer one came
/// after it, so what was committed is answered only where nothing let go stood short of it: the peel casts again
/// past the last layer answered where it did.
///
/// **Its own loop and not `queryScene`'s**: the queue's registers stay out of every other traversal, and the
/// peel's site is still one.
Layers queryLayers(SceneQuery asked)
{
    rayQueryEXT query;
    rayQueryInitializeEXT(
        query, sceneTop, asked.mFlags, asked.mMask, asked.mFrom, asked.mTmin, asked.mAlong, asked.mTmax);

    Layers layers = noLayers();
    float letGo = LAYER_NONE_AT;
    uint blocked = 0u;
    while (rayQueryProceedEXT(query))
    {
        if (rayQueryGetIntersectionTypeEXT(query, false) != gl_RayQueryCandidateIntersectionTriangleEXT)
            continue;

        RTX_READ_CANDIDATE(query, candidate)
        const float coneWidth = asked.mConeWidth + asked.mConeSpread * candidate.mAt;
        TriangleEdges edges = TriangleEdges(vec3(0.0), vec3(0.0));
        if (coneWidth > 0.0)
            RTX_READ_CANDIDATE_EDGES(query, edges)
        const float dither = asked.mDithered != 0u ? softEdgeDither(asked.mDitherKey, candidate) : 1.0;
        bool seenThrough;
        if (!candidateStops(candidate, edges, asked.mAlong, coneWidth, MEET_AS_SOLID, asked.mDetailed != 0u, dither,
                0u, blocked, seenThrough))
            continue;
        if (!seenThrough)
        {
            rayQueryConfirmIntersectionEXT(query);
            continue;
        }

        const uint kind = rayQueryGetIntersectionInstanceShaderBindingTableRecordOffsetEXT(query, false);
        const uvec4 hit = uvec4(
            candidate.mInstance | kind << LAYER_KIND_SHIFT, candidate.mPrimitive, floatBitsToUint(candidate.mBary));
        uint ahead = 0u;
        [[unroll]] for (uint slot = 0u; slot < LAYERS_KEPT; ++slot)
            ahead += layers.mAt[slot] <= candidate.mAt ? 1u : 0u;
        letGo = min(letGo, ahead < LAYERS_KEPT ? layers.mAt[LAYERS_KEPT - 1u] : candidate.mAt);
        [[unroll]] for (uint slot = LAYERS_KEPT - 1u; slot > 0u; --slot)
        {
            layers.mAt[slot] = slot > ahead ? layers.mAt[slot - 1u] : slot == ahead ? candidate.mAt : layers.mAt[slot];
            layers.mHit[slot] = slot > ahead ? layers.mHit[slot - 1u] : slot == ahead ? hit : layers.mHit[slot];
        }
        layers.mAt[0] = ahead == 0u ? candidate.mAt : layers.mAt[0];
        layers.mHit[0] = ahead == 0u ? hit : layers.mHit[0];
        if (ahead == LAYERS_KEPT - 1u)
            rayQueryConfirmIntersectionEXT(query);
    }

    const bool committed = rayQueryGetIntersectionTypeEXT(query, true) != gl_RayQueryCommittedIntersectionNoneEXT;
    const float end = committed ? rayQueryGetIntersectionTEXT(query, true) : LAYER_NONE_AT;
    [[unroll]] for (uint slot = 0u; slot < LAYERS_KEPT; ++slot)
        layers.mCount += layers.mAt[slot] < end ? 1u : 0u;

    if (committed && end <= letGo)
    {
        const uvec4 hit = uvec4(rayQueryGetIntersectionInstanceCustomIndexEXT(query, true)
                | rayQueryGetIntersectionInstanceShaderBindingTableRecordOffsetEXT(query, true) << LAYER_KIND_SHIFT,
            rayQueryGetIntersectionPrimitiveIndexEXT(query, true),
            floatBitsToUint(rayQueryGetIntersectionBarycentricsEXT(query, true)));
        [[unroll]] for (uint slot = 0u; slot <= LAYERS_KEPT; ++slot)
        {
            layers.mAt[slot] = slot == layers.mCount ? end : layers.mAt[slot];
            layers.mHit[slot] = slot == layers.mCount ? hit : layers.mHit[slot];
        }
        ++layers.mCount;
    }
    layers.mMissesPast = !committed && letGo == LAYER_NONE_AT;
    return layers;
}

/// The next surface the eye's ray `asked` meets from its start on, off what `layers` kept of it, or off a new
/// traversal (`queryLayers`) where they hold nothing from there on: the answer `queryScene` would make.
///
/// **A layer short of the start is passed**, as a ray from it does not meet it: the start is where the peel
/// stepped past the last (`peelStartPast`), and a layer that close behind it is the same surface again.
SceneAnswer nextLayer(inout Layers layers, SceneQuery asked)
{
    [[dont_unroll]] while (layers.mCount > 0u && layers.mAt[0] < asked.mTmin)
        dropNearestLayer(layers);
    if (layers.mCount == 0u && !layers.mMissesPast)
        layers = queryLayers(asked);

    SceneAnswer answer = unansweredScene();
    answer.mDistance = asked.mTmax;
    if (layers.mCount > 0u)
    {
        const uvec4 hit = layers.mHit[0];
        answer = SceneAnswer(1u, layers.mAt[0], 0u, hit.x & ((1u << LAYER_KIND_SHIFT) - 1u), hit.y,
            uintBitsToFloat(hit.zw), hit.x >> LAYER_KIND_SHIFT);
        dropNearestLayer(layers);
    }
    return answer;
}

/// A ray one step of a walk leaves for the traversal that answers it, or none: `mTraced` is false where the
/// answer is known without one — a light within `SHADOW_BIAS`, a picture with its shadows off.
///
/// **A request and not a call**, so a walk traces every ray it casts at the one `queryScene` of the loop
/// that steps it: AMD's Windows compiler writes a whole traversal at every such site (`queryScene`).
struct RayAsk
{
    bool mTraced;
    SceneQuery mQuery;
};

/// What came back for a `RayAsk`: whether it was traced, and what the traversal answered where it
/// was.
struct RayAnswer
{
    bool mTraced;
    SceneAnswer mMet;
};

/// The step every walk's record (`SkyPassageRun`, `GatherRun` and the rest) stands at where none of
/// it is under way: the record's answer is then what the walk came to.
const uint RUN_IDLE = 0u;

RayAsk noRay()
{
    return RayAsk(false, SceneQuery(vec3(0.0), 0.0, vec3(0.0, 0.0, 1.0), 0.0, 0u, 0u, 0u, 0u, 0.0, 0.0, 0u, 0u));
}

RayAsk rayOf(SceneQuery query)
{
    return RayAsk(true, query);
}

/// Traces `asked` where it asks a ray, and answers it: a request's synchronous form, for an asker
/// that waits on its one ray where it stands.
RayAnswer answerAsked(RayAsk asked)
{
    return asked.mTraced ? RayAnswer(true, queryScene(asked.mQuery))
                         : RayAnswer(false, unansweredScene());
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
///
/// **NVIDIA's bound for a hardware traversal** (*Solving Self-Intersection Artifacts in DirectX Raytracing*,
/// NVIDIA developer blog, 2022), the one that holds on a card whose own ray-triangle test rounds: the point
/// is mixed in the mesh's own space, base corner last, and carried into the world with the translation last;
/// its error is bounded in the mesh's space by the corner's size and the triangle's extent (`c1` covers
/// RTX's test, and the article says the bound is the hardware's) and in the world by the placement's.
void placeHit(inout Hit hit, vec3 corners[3], vec2 bary, mat4x3 toWorld, mat4x3 toObject)
{
    const float c0 = 5.9604644775390625e-8;
    const float c1 = 1.788139769587360206060111522674560546875e-7;
    const float c2 = 1.19209317972490680404007434844970703125e-7;

    const vec3 first = corners[1] - corners[0];
    const vec3 second = corners[2] - corners[0];
    const vec3 local = corners[0] + (first * bary.x + second * bary.y);
    const mat3 turn = mat3(toWorld);
    const vec3 placed = toWorld[3] + (turn[0] * local.x + (turn[1] * local.y + turn[2] * local.z));
    hit.mPosition = placed;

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
    hit.mRounding = scale * dot(localError, abs(crossed)) + dot(placedError, abs(normal * scale));
}

/// How wide `asked`'s cone was where it met what `met` holds.
float footprintOf(SceneQuery asked, SceneAnswer met)
{
    return asked.mConeWidth + asked.mConeSpread * met.mDistance;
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
    const GpuInstance placement = instanceAt(instance);
    const mat4x3 toWorld = toWorldOf(placement);
    const mat4x3 toObject = toObjectOf(placement);
    hit.mMesh = placement.mMesh;
    const GpuMesh mesh = meshAt(hit.mMesh);
    hit.mCorner = triangleCorners(mesh, primitive);

    vec3 corners[3];
    trianglePositions(mesh, hit.mCorner, corners);
    hit.mEdges = triangleEdges(corners, toWorld);
    placeHit(hit, corners, bary, toWorld, toObject);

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

/// Where `met` stands, as `committedHit` places it: the same corners, the same placement and the same
/// rounding, and nothing it reads beyond them.
PlacedHit placedHitOf(SceneAnswer met, SceneQuery asked)
{
    PlacedHit placed = PlacedHit(false, vec3(0.0), 0.0, 0.0, 0.0);
    if (met.mCommitted == 0u)
        return placed;

    const GpuInstance placement = instanceAt(met.mInstance);
    const GpuMesh mesh = meshAt(placement.mMesh);
    vec3 corners[3];
    trianglePositions(mesh, triangleCorners(mesh, met.mPrimitive), corners);
    Hit hit = noHit();
    placeHit(hit, corners, met.mBary, toWorldOf(placement), toObjectOf(placement));
    return PlacedHit(true, hit.mPosition, hit.mRounding, footprintOf(asked, met), met.mDistance);
}

/// Whether `met` met something and how far: all a walk's step past its start reads of a ray's answer.
PlacedHit reachOf(SceneAnswer met)
{
    return PlacedHit(met.mCommitted != 0u, vec3(0.0), 0.0, 0.0, met.mDistance);
}

/// What a ray toward a light met: whether a surface stopped it outright, and what the surfaces it crossed
/// let through.
///
/// **Two numbers, because two filters want them apart.** Whether the ray was stopped is the one bit a
/// shadow denoiser filters (`CHANNEL_SHADOWED`, `CHANNEL_LAMPED`), and what a leaf or a pane let through is
/// a fraction the same ray measures exactly — so it stays in the light the bit multiplies, and nothing
/// blurs it.
struct Passage
{
    /// One where nothing opaque stood in the way, and nought where something did.
    float mOpen;

    /// What the translucent surfaces crossed let through, from nought to one.
    float mThrough;

    /// How far along the ray the solid that stopped it stood, or `SHADOW_PENUMBRA_CLEAR` where nothing did:
    /// what the penumbra's width is made of (`skyPenumbra`, `lampPenumbra`). A path bent at the water holds
    /// the distance at its source's own cone whose penumbra its two legs' is (`joinedPassage`).
    float mOccluder;
};

/// What a light nothing stands in front of answers.
Passage openPassage()
{
    return Passage(1.0, 1.0, SHADOW_PENUMBRA_CLEAR);
}

/// What the ray from `from` to what stands `distance` away along `towards` meets, past the surfaces whose
/// faces `faces` does not cull (`skyLightAsk`, `lampLightAsk` and `ambientAsk` say which), as the ray a walk
/// asks, and `passageAnswered` what it answered.
///
/// **No cone, so level zero.** JCGT 10(1) 2021 finds level zero slower than a cone level in every scene it
/// tries, but its finding is about the *fetch* and this path's cost is the *level*: a width of nought is
/// answered at once, skipping the texel count's load in `coneLod` and a determinant and two logarithms in
/// `coneBase` at every candidate, which saves more than the cache gives back on every place tried.
///
/// **A light nearer than `SHADOW_BIAS` is open.** A candle on a table asks for a ray of next to no length,
/// and one of none or less is a `tmax` under the `tmin`, which `rayQueryInitializeEXT` leaves undefined: a
/// hang or a garbage answer rather than an empty one. Nothing stands between a point and a light that near.
///
/// **A translucent surface dims the light rather than stopping it**, and the order it is met in does not
/// matter: the answer is a product, which makes the shadow the cheap half of transparency (the eye needs its
/// layers sorted). Taken as `blockedBy`'s sum and not as the product itself, because a float product does
/// care.
///
/// **`TerminateOnFirstHit` stays, but where the occluder's distance is read.** A translucent candidate is
/// never confirmed, so traversal walks past it and keeps the early out for the first thing that does stop the
/// ray. The first in traversal's order is not the nearest, and a penumbra made of a roof five hundred units
/// on blurred away the contact shadow of a hand two units over a table; so a ray whose penumbra the shadow
/// denoiser reads runs to the nearest solid.
///
/// @param from where the ray starts, already off its surface (`leaveSurface`).
/// @param faces the ray flags that cull one face or none.
/// @param nearest whether `Passage::mOccluder` must be the nearest solid's — a split ray's, whose
///        penumbra is read.
RayAsk passageAsk(vec3 from, vec3 towards, float distance, uint faces, bool nearest)
{
    if (distance <= SHADOW_BIAS)
        return noRay();

    // **And the mediums**, which only this ray and `mediumAlong` meet: a medium dims the light that
    // crosses it, and `candidateStops` asks its class in place of the mask.
    return rayOf(SceneQuery(from, 0.0, towards, distance,
        (nearest ? gl_RayFlagsNoneEXT : gl_RayFlagsTerminateOnFirstHitEXT) | faces,
        solidMask(frame.mRayMask) | MASK_MEDIUM, MEET_WALK_PAST, 0u, 0.0, 0.0, 0u, 0u));
}

/// What a `passageAsk` met: open where it asked no ray.
Passage passageAnswered(RayAnswer answered)
{
    if (!answered.mTraced)
        return openPassage();

    const bool stopped = answered.mMet.mCommitted != 0u;
    return Passage(stopped ? 0.0 : 1.0, stopped ? 1.0 : throughBlocked(answered.mMet.mBlocked),
        stopped ? answered.mMet.mDistance : SHADOW_PENUMBRA_CLEAR);
}

/// `passageAnswered`'s two halves as one number. **The product is exact**: the open half is nought
/// or one, so it either is the other half or is nought, and every caller reads what it read before
/// the two were apart.
float throughAnswered(RayAnswer answered)
{
    const Passage passage = passageAnswered(answered);
    return passage.mOpen * passage.mThrough;
}

/// What the ray from `from` toward the sun or a moon along `towards` meets, `distance` long, in `Passage`'s
/// two halves, and the nearest solid's distance where `nearest` asks (`passageAsk`).
///
/// **Every face stops it, which is the rasterizer's rule.** Its shadow map is drawn with `GL_CULL_FACE` off
/// unless `[Shadows] use front face culling` asks otherwise, and with it on it keeps the faces turned away
/// from the light: under either, a single-sided wall casts whichever way it faces. The content leans on it:
/// a quasi-exterior is an interior's shell, which faces in, stood under the sun.
RayAsk skyLightAsk(vec3 from, vec3 towards, float distance, bool nearest)
{
    return passageAsk(from, towards, distance, gl_RayFlagsNoneEXT, nearest);
}

/// The same for a lamp `distance` away along `towards`.
///
/// **Only a face turned away from the point casts**, so the ray culls the front faces.
RayAsk lampLightAsk(vec3 from, vec3 towards, float distance, bool nearest)
{
    return passageAsk(from, towards, distance, gl_RayFlagsCullFrontFacingTrianglesEXT, nearest);
}

/// The ray asking how much of the ambient along `towards` reaches `from`, past whatever stands within
/// `distance`: `throughAnswered` of it.
///
/// **Every face stops it, the one turned toward `from` included.** What this asks is not a lamp's question
/// but whether anything stands over the point — the pillow over the sheet, the floor under a lid — so a
/// surface met from the side it faces stands over the point as much as one met from behind.
RayAsk ambientAsk(vec3 from, vec3 towards, float distance)
{
    return passageAsk(from, towards, distance, gl_RayFlagsNoneEXT, false);
}

/// A ray in the world: where it leaves from and which way it goes, unit. `Ray` in `camera.h` is a
/// pixel's ray relative to the eye; this is one any shader traces from anywhere.
struct WorldRay
{
    vec3 mFrom;
    vec3 mAlong;
};

/// Which surfaces an asker's ray meets and how, for `surfaceWithin`.
struct RayRule
{
    /// Which instances stop the ray.
    uint mMask;

    /// How a surface the eye would see through is met: walked past, `MEET_WALK_PAST`, which is the eye's
    /// own rule — `visibility.comp` peels those and commits what stands behind them — or by chance,
    /// `MEET_BY_CHANCE`.
    uint mMeet;

    /// The same division again, and the same two askers — `facingFor`. Where the picture ends is where
    /// the eye's own ray ends, and the eye culls.
    bool mDraws;
};

/// How far the nearest surface that stops a ray is along it, at most `reach` away.
///
/// **Traversal and the cutout, and no material resolved at all.** An asker that wants a distance would pay
/// for the whole of `resolveAsked` otherwise (the plane, the shading normal, the emissive, and for ground the
/// entire layer stack with a mask read apiece) to read one float back. The cutout still runs, or the ray
/// would stop in the holes of a mask.
///
/// **`reach` is the answer as well as the limit**, which makes such a ray short: an asker that only cares
/// whether anything stands within a band hands over the band, and reads a miss as *no nearer than that*.
///
/// @param rule which surfaces stop the ray and how it meets them — `RayRule`. `solidWithinAsk` asks
///        for solids alone, met as nearest things and from either face.
SceneQuery surfaceWithinQuery(WorldRay ray, float tmin, float reach, Cone cone, RayRule rule)
{
    return SceneQuery(ray.mFrom, tmin, ray.mAlong, reach, facingFor(rule.mDraws), rule.mMask, rule.mMeet,
        rule.mDraws ? 1u : 0u, cone.mWidth, cone.mSpread, 0u, 0u);
}

/// What a `surfaceWithinQuery` with this `reach` answered.
float withinOf(SceneAnswer met, float reach)
{
    return met.mCommitted != 0u ? met.mDistance : reach;
}

float surfaceWithin(WorldRay ray, float tmin, float reach, Cone cone, RayRule rule)
{
    return withinOf(queryScene(surfaceWithinQuery(ray, tmin, reach, cone, rule)), reach);
}

/// **Where the eye's view ends along `ray`**, which is the eye's own or one through a column or a traced pixel of
/// it: the first surface the camera draws (`worldMask`), walking past what a ray meets by chance, out to
/// `frame.mFar`, which a ray that met nothing answers. What the fog's columns and the sprites' composite march to.
float eyeViewEnds(WorldRay ray, Cone cone)
{
    return surfaceWithin(ray, 0.0, frame.mFar, cone, RayRule(worldMask(frame.mRayMask), MEET_WALK_PAST, true));
}

RayAsk solidWithinAsk(WorldRay ray, float tmin, float reach, Cone cone)
{
    return rayOf(surfaceWithinQuery(ray, tmin, reach, cone, RayRule(solidMask(frame.mRayMask), MEET_BY_CHANCE, false)));
}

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
    /// (`storeStageSolid`).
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
    const float height = sampleDiffuse(material.mNormal, point).a;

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
                        height += maps.mShares[place] * sampleDiffuse(maps.mSlots[place], sheet).a;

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
                at.mAt += parallaxShift(layerEye, sampleDiffuse(layer.mNormal, at).a);

            const bool authored = HAS_MAPS && layerAuthored(layer, sceneTexels());
            const vec4 read = sampleDiffuse(layer.mDiffuse, at);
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
        albedo = sampleDiffuse(material.mDiffuse, point).rgb;

    // **The rows read again past the stack, for what only the reads below take**: the material's tints and its
    // dark, emissive and sheet maps, and the mesh's second coordinates. A row is loaded where it is read, whole,
    // so read once ahead of the stack its every field stood in a register through each layer's reads, where a
    // stage's registers peak: fourteen of the material's alone, a wave of every stage on RADV
    // (`docs/research/2026-11-15-radv-wave-tiers.md`). What the code ahead of the stack read as well is the same
    // load, which the compiler makes once. Refused: the placement's row read again for its opacity, a register
    // more in the eye's stage.
    const GpuMesh meshPast = meshAt(hit.mMesh);
    const GpuMaterial materialPast = materialAt(instance.mMaterial);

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
        const vec2 gloss = sampleDiffuse(materialPast.mSpecular, point).rg;
        surface.mSpecular = vec3(DIELECTRIC_F0 * gloss.x) * tint;
        surface.mRoughness = gloss.y;
    }
    else if (specularMap)
    {
        // **A `_spec` map is a metalness, a perceptual roughness and an occlusion**, a classic one converted
        // with its diffuse on the host (`ConversionPass`). The occlusion is of the relief no ray meets, since a
        // ray stops at the mesh; what real geometry occludes the traced bounce and `ambientRayOf`'s ray already
        // find. The scattering in its alpha is not read: the BC1 maps most of the content ships cannot carry it.

        const vec4 painted = sampleDiffuse(materialPast.mSpecular, point);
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

    // And the lobe, for the tint's reason: a dark map is light painted in.
    if (HAS_MAPS)
        surface.mSpecular *= dark.rgb;

    // The alpha only where an alpha is read at all: an opaque surface's is never written to the
    // frame, and the peel reads `mOpacity` as whether there is a layer to peel.
    if (seenThrough)
        surface.mOpacity *= dark.a;

    // **A see-through surface glows by the share a blend in display values draws** (`displayBlendShare`), as
    // every reader weighs a layer's light by its alpha after: a Dunmer Lanterns Replacer glow card, bright
    // everywhere and faded by its alpha alone, stood out as a card where the rasterizer draws it barely there.
    // The colour's glow by the colour the albedo puts it at. **In the original's units**, which the eye sees at
    // `SHOWN_WHITE`'s (`seenGlowOf`) and a bounce carries at its own (`landingGlowOf`).
    surface.mEmissiveColour *= displayBlendShare(surface.mAlbedo * surface.mEmissiveColour, surface.mOpacity);

    // At its own unit too: the draugrs' eye glow is bound on their second set.
    if (holdsTexture(materialPast.mEmissive))
    {
        const uint unit = (materialPast.mFlags >> MATERIAL_EMISSIVE_UNIT_SHIFT) & MATERIAL_UNIT_MASK;
        const vec3 glow = sampleDiffuse(materialPast.mEmissive,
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

/// What a peel weighs a layer by, and the plane it stands on, which tells whether it lies on the solid behind it
/// (`liesOn`): its triangle's, as `committedHit` takes its edges and `planeOf` its normal.
struct LayerWeight
{
    float mOpacity;
    vec3 mPlane;
};

/// What a peel weighs the surface `asked` met (`met`) by where it is a layer, its opacity alone, as `resolve`
/// reads it (`Surface::mOpacity`) and with none of the rest: one where the surface is all there. For a walk that
/// passes its layers and resolves only what it ends on, past its loop (`visibility.comp`).
///
/// **The same texel `resolve` reads**, on the material's own sheet where the hit's normal map shifts it
/// (`shiftToRelief`), by the dark map's alpha.
LayerWeight layerWeightOf(SceneAnswer met, SceneQuery asked)
{
    const Hit hit = committedHit(met.mInstance, met.mPrimitive, met.mBary, met.mDistance, footprintOf(asked, met));
    const vec3 plane = planeOf(hit.mEdges);
    const GpuInstance instance = instanceAt(hit.mInstance);
    const GpuMaterial material = materialAt(instance.mMaterial);
    const float opacity = surfaceOpacity(instance, material);
    if (!isSeenThrough(opacity, material))
        return LayerWeight(1.0, plane);

    const GpuMesh mesh = meshAt(hit.mMesh);
    const SurfaceCone cone = surfaceConeAt(hit.mEdges, asked.mAlong);
    const bool detailed = asked.mDetailed != 0u;
    vec2 uv[3];
    triangleUvs(hit.mCorner, uv);
    TexturePoint point = texturePoint(uv, hit.mBary, material.mTextureTransform, cone, hit.mFootprint, detailed);
    if (readsNormalMap(hit, material, detailed, NORMAL_MAP_MARCHES) && (material.mFlags & MATERIAL_PARALLAX) != 0u)
    {
        const ReliefFrame relief
            = reliefFrameOf(uv, material.mTextureTransform, cone, plane, carriedNormalOf(hit, plane));
        shiftToRelief(point, hit, material, onSheet(relief, -asked.mAlong), reliefBoundsOf(material.mRelief),
            NORMAL_MAP_MARCHES);
    }

    return LayerWeight(sampledOpacity(opacity, material, point)
            * darkAt(material, instance.mMaterial, mesh, hit.mCorner, hit.mBary, point, cone, hit.mFootprint, detailed).a,
        plane);
}

/// The ray that finds the surface a ray meets, to the reach, resolved (`resolveAsked`).
///
/// @param cone how wide the ray's cone starts — nothing for a primary ray, and for a reflection
///        whatever the pixel had already spread to at the water — and how much wider it gets per
///        unit travelled.
/// @param draws whether this ray draws the picture — `facingFor`. A reflection and the bed under a
///        waterline pixel do; a bounce carries light and does not.
RayAsk traceAsk(WorldRay ray, float tmin, Cone cone, uint mask, bool draws)
{
    // No blanket opaque flag: the per-instance bits the build set from each material are what decide
    // whether traversal stops to ask, and forcing opacity here would override them and put every leaf
    // back inside the card it was painted on.
    return rayOf(SceneQuery(ray.mFrom, tmin, ray.mAlong, frame.mReach, facingFor(draws), mask, MEET_BY_CHANCE,
        draws ? 1u : 0u, cone.mWidth, cone.mSpread, 0u, 0u));
}

/// The same numbers off a surface already resolved, where the stage resolves it for its own shading.
PlacedHit placedHitOf(Surface surface)
{
    return PlacedHit(surface.mHit, surface.mPosition, surface.mRounding, surface.mFootprint, surface.mDistance);
}

/// What `asked` met, resolved: its committed triangle, its cone opened over the distance it went, at the
/// detail it asked for, or no surface where it met nothing.
///
/// **Once for every surface a stage shades**, so the code that reads a material is in a stage once: at the
/// traversal that answered, the eye's own among them, or, for a walk that reads only whether and how far its
/// rays went (`stepWater`), once after the walk, from the ask made again (`waterPathAsk`).
Surface resolveAsked(SceneAnswer met, SceneQuery asked)
{
    Hit hit = noHit();
    if (met.mCommitted != 0u)
        hit = committedHit(met.mInstance, met.mPrimitive, met.mBary, met.mDistance, footprintOf(asked, met));

    return resolve(hit, asked.mFrom, asked.mAlong, asked.mDetailed != 0u, NORMAL_MAP_MARCHES);
}

#endif
