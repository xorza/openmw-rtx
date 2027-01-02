#ifndef OPENMW_COMPONENTS_RTXVULKAN_SHADERS_LIB_MATERIAL_GLSL
#define OPENMW_COMPONENTS_RTXVULKAN_SHADERS_LIB_MATERIAL_GLSL

// What a material says of a surface before anything is resolved: whether it is seen through and how it is
// cut, the texture point a candidate reads its alpha at, and the reads of a mod's maps.

#include "colour.h"
#include "look.h"
#include "scene.h"
#include "shared/ground.h"
#include "bindings.glsl"
#include "geometry.glsl"
#include "share.glsl"
#include "texturing.glsl"
#include "variants.glsl"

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
    return sampledOpacity(opacity, sampleAt(material.mDiffuse, point).a);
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
    return sampleAt(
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
    return sampleAt(material.mDark,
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
///        the landing a wave short on AMD's Windows driver (`.notes/research/2026-11-09-sheet-span.md`).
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
    return sampleAt(material.mEnvironment, sheet).rgb * colour;
}

#endif
