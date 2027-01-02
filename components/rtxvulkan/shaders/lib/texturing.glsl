#ifndef OPENMW_COMPONENTS_RTXVULKAN_SHADERS_LIB_TEXTURING_GLSL
#define OPENMW_COMPONENTS_RTXVULKAN_SHADERS_LIB_TEXTURING_GLSL

#extension GL_EXT_control_flow_attributes : require

// Reading a texture at the level the ray's cone can resolve, and taking the painted-in lighting back out of
// it.

#include "look.h"
#include "scene.h"
#include "basis.glsl"
#include "bindings.glsl"
#include "geometry.glsl"
#include "ground.glsl"
#include "normaldecode.glsl"

/// What the hit's own triangle contributes to a mip level, before any texture is named.
///
/// **One statement of the half of `coneBase` that every point on a hit's triangle shares.** A hit builds
/// several points there, one a map's own coordinates, each needing the same square root, divide and dot against
/// the ray; the triangle and the ray are one pair per hit, so this is worked out once and handed over.
struct SurfaceCone
{
    /// Twice the triangle's area in the world. Nought for a degenerate one, which reads level zero.
    float mArea;

    /// A surface seen edge-on covers more of itself per pixel, and the cone's footprint on it grows
    /// by the same factor. Floored, because a grazing hit sends it to infinity.
    float mFacing;

    /// How the second and the third corner's weights change across the triangle's plane, per world
    /// unit: what carries a step on the surface onto the texture, as `t1 dot(step, mToSecond) +
    /// t2 dot(step, mToThird)` for the texture's two edges `t1` and `t2`.
    vec3 mToSecond;
    vec3 mToThird;

    /// The ellipse a cone one unit wide makes on the surface, carried onto the second and the third corner's
    /// weights: its short axis across the ray, one unit long, in `x`, and its long axis along the ray's shadow
    /// on the plane, `1 / mFacing` long, in `y`. The dot products of the axes with `mToSecond` and `mToThird`,
    /// which is all a point or `slopesUnder` reads of the axes.
    ///
    /// **What `mFacing` folds into one level, kept apart.** An isotropic read takes the long axis for both, so
    /// a surface seen at a grazing angle (most of the ground in most exterior frames) is blurred across the ray
    /// by the stretch along it; a read along both axes keeps the short one sharp (Akenine-Möller et al.,
    /// *Improved Shader and Texture Level of Detail Using Ray Cones*, JCGT 10(1) 2021).
    vec2 mSecondSpread;
    vec2 mThirdSpread;
};

/// @param edges the triangle's two edges in the world. Their cross product's length is twice its
///        area; the texel area in `coneLod` is doubled the same way, so the two cancel in the ratio.
SurfaceCone surfaceConeAt(TriangleEdges edges, vec3 direction)
{
    const vec3 crossed = cross(edges.mFirst, edges.mSecond);
    const float area = length(crossed);
    if (!(area > 0.0))
        return SurfaceCone(0.0, 1.0, vec3(0.0), vec3(0.0), vec2(0.0), vec2(0.0));

    const vec3 normal = crossed / area;
    const float facing = max(abs(dot(normal, direction)), 1e-3);

    // Where the ray's shadow on the plane is nothing, the ray meets the plane square and the ellipse
    // is a circle: any axis in the plane serves.
    const vec3 shadow = direction - normal * dot(direction, normal);
    const float shadowLength = length(shadow);
    const vec3 along = shadowLength > 1e-6 ? shadow / shadowLength : tangentTo(normal);

    const float squared = area * area;
    const vec3 toSecond = cross(edges.mSecond, crossed) / squared;
    const vec3 toThird = cross(crossed, edges.mFirst) / squared;
    const vec3 coneAcross = cross(normal, along);
    const vec3 coneAlong = along / facing;
    return SurfaceCone(area, facing, toSecond, toThird, vec2(dot(coneAcross, toSecond), dot(coneAlong, toSecond)),
        vec2(dot(coneAcross, toThird), dot(coneAlong, toThird)));
}

/// The world's length of one unit of the sheet `transform` lays on a triangle whose corners stand at `uv` on its
/// texture and whose edges span `area` in the world (`SurfaceCone::mArea`): the square root of its area in the
/// world over its area on the sheet, so a texture stretched unevenly takes the mean of its two stretches. Nought
/// where the sheet has no area.
float worldPerSheetOf(vec2 uv[3], vec4 transform, float area)
{
    const vec2 across = (uv[1] - uv[0]) * transform.xy;
    const vec2 down = (uv[2] - uv[0]) * transform.xy;
    const float sheetArea = abs(across.x * down.y - down.x * across.y);
    return sheetArea > 0.0 ? sqrt(area / sheetArea) : 0.0;
}

/// What carries a way in the world into the relief a triangle's sheet is marched through (`reliefToward`): how
/// far across and down the sheet a step along it goes, and how far up the relief, each in the sheet's units
/// over its world length of one (`worldPerSheetOf`). On a sheet laid square and even along the mesh's own
/// tangents it is their frame.
///
/// **The sheet's own gradients and not the mesh's tangents**, so the relief stands in the world as one solid:
/// the texel a march shows from one eye is the one a march from any other eye shows along the ray to the same
/// point, which is what the eye's motion measured to that point promises (`storedMotionOf`). A frame laid off
/// the mesh's tangents, unit and square, parts from the sheet wherever the texture is stretched, sheared or
/// turned against them, and the history a temporal filter fetched along the motion was another texel's: the
/// stone swam under every step aside (`.notes/research/2026-11-21-relief-frame-swim.md`).
///
/// **Up along the shading normal**, a height over the plane carried to the plane's square, so the relief bends
/// with a smooth mesh and parts at none of its edges, while a point of it stays one point whichever ray finds
/// it.
struct ReliefFrame
{
    vec3 mAcross;
    vec3 mDown;
    vec3 mUp;
};

/// The relief's frame on a triangle whose corners stand at `uv` on its texture under the sheet `transform`, of the
/// cone `cone` and the plane `plane`, under the shading normal `normal`.
///
/// **A normal along its own plane is held a thousandth off it**, as `surfaceConeAt` floors a grazing ray, where
/// the height over the plane is a division by nought.
ReliefFrame reliefFrameOf(vec2 uv[3], vec4 transform, SurfaceCone cone, vec3 plane, vec3 normal)
{
    const vec2 across = (uv[1] - uv[0]) * transform.xy;
    const vec2 down = (uv[2] - uv[0]) * transform.xy;
    const vec3 alongAcross = cone.mToSecond * across.x + cone.mToThird * down.x;
    const vec3 alongDown = cone.mToSecond * across.y + cone.mToThird * down.y;
    const float stretch = worldPerSheetOf(uv, transform, cone.mArea);
    const vec3 lifted = dot(plane, normal) < 0.0 ? -plane : plane;
    const vec3 up = lifted / max(dot(normal, lifted), 1e-3);
    return ReliefFrame((alongAcross - up * dot(normal, alongAcross)) * stretch,
        (alongDown - up * dot(normal, alongDown)) * stretch, up);
}

/// The way `way` in the world as the relief's frame `frame` reads it.
vec3 onSheet(ReliefFrame frame, vec3 way)
{
    return vec3(dot(frame.mAcross, way), dot(frame.mDown, way), dot(frame.mUp, way));
}

/// The variance of the shading normal's slopes over the ellipse a cone `footprint` wide makes on the
/// surface, both axes together, which is what `widenedRoughness` takes.
///
/// **Exact for the normal a hit shades with**, which is `m / |m|` for `m` the corner normals interpolated
/// by the corner weights.
///
/// @param secondTurn,thirdTurn,interpolated `Hit::mSecondTurn`, `mThirdTurn` and `mShading`: the
///        differences and `m`, in world space and not unit. Nought where the mesh has no normals,
///        which bends nothing.
float slopesUnder(SurfaceCone cone, vec3 secondTurn, vec3 thirdTurn, vec3 interpolated, float footprint)
{
    // Floored and not tested: a mesh with no normals has no differences either, and bends nothing.
    const float squared = max(dot(interpolated, interpolated), 1e-20);
    const vec3 normal = interpolated * inversesqrt(squared);
    const vec3 across = secondTurn * cone.mSecondSpread.x + thirdTurn * cone.mThirdSpread.x;
    const vec3 along = secondTurn * cone.mSecondSpread.y + thirdTurn * cone.mThirdSpread.y;
    const vec3 bentAcross = across - normal * dot(normal, across);
    const vec3 bentAlong = along - normal * dot(normal, along);

    return footprint * footprint / 16.0 * (dot(bentAcross, bentAcross) + dot(bentAlong, bentAlong)) / squared;
}

/// A base at or below which every texture reads its finest level, whatever its own resolution adds.
///
/// **Both a sentinel and a threshold, and nothing has to know which a given point is**: a ray with no cone is
/// given this so `coneLod` loads no texel count for it, and a base that reaches it honestly would clamp to
/// the finest level anyway (the largest `0.5 * log2(w * h)` a `maxImageDimension2D` of 16384 allows is 14).
const float TEXTURE_FINEST_BASE = -64.0;

/// Every term of the level but the texture's own resolution: the texture-to-world area ratio of the
/// triangle, the cone's width where it landed, and the angle the surface presents.
///
/// **The ratio and not the coordinates it was measured from**, because a mesh's own texture coordinates are
/// not the only parameterisation a surface reads a sheet through: a sphere map is indexed by where the eye is,
/// and `spherePoint` measures the same ratio for it.
///
/// @param uvArea twice the triangle's area in the texture's own coordinates, against `cone.mArea`,
///        which is twice its area in the world. Doubled on both sides, so the two cancel.
/// @param coneWidth how wide the ray's cone is where it landed, or zero for a ray that carries no
///        cone at all — which is every shadow ray, and which reads the finest level.
float coneBaseOf(float uvArea, SurfaceCone cone, float coneWidth)
{
    if (!(coneWidth > 0.0) || !(cone.mArea > 0.0) || !(uvArea > 0.0))
        return TEXTURE_FINEST_BASE;

    // The frame's bias rides in the base, so every read through a `TexturePoint` — the albedo,
    // the mask, the emissive map, each ground layer — moves by the same levels. `mLevelBias`
    // says what it is for.
    return 0.5 * log2(uvArea / cone.mArea) + log2(coneWidth) - log2(cone.mFacing) + frame.mLevelBias;
}

/// The same for a triangle read through the mesh's own texture coordinates.
float coneBase(vec2 uv0, vec2 uv1, vec2 uv2, SurfaceCone cone, float coneWidth)
{
    const float uvArea = abs((uv1.x - uv0.x) * (uv2.y - uv0.y) - (uv2.x - uv0.x) * (uv1.y - uv0.y));

    return coneBaseOf(uvArea, cone, coneWidth);
}

/// Where on a texture a hit lands, and how coarse a level the ray's cone can still tell apart there.
///
/// **One statement of a hit's place on a sheet, for every read made of that sheet**: a surface reads its
/// albedo, opacity and emissive map off one transform, so the three transformed corners are worked out once
/// per transform and handed to every read.
struct TexturePoint
{
    /// The hit, in the texture's own coordinates.
    vec2 mAt;

    /// The level any texture on this sheet is read at, before its own resolution is added.
    ///
    /// **The answer and not what it was made from**: carrying the three transformed corners to every sampler
    /// to take the same determinant again was eight floats through the call chain for one scalar that every map
    /// on the triangle shares.
    float mBase;

    /// The footprint's two axes in the texture's own coordinates, for `textureGrad`, and whether the
    /// read is along them: a surface the eye sees (`texturePoint`'s `anisotropic`). The frame's
    /// level bias is in their length.
    vec2 mAcross;
    vec2 mAlong;
    bool mAnisotropic;

    /// The level the read resolves, before the texture's own resolution is added: `mBase` where it
    /// is read at the long axis's level, and the area of what it averages where it is read along
    /// the footprint — `texturePoint` says how much that is.
    float mResolved;
};

/// @param transform mesh texture coordinates to this texture's, as `uv * xy + zw`.
/// @param anisotropic whether the texture is read along the footprint's two axes rather than at the
///        level of its long one: a surface the eye sees — `resolve`'s `detailed` — and the cutout
///        the eye's own traversal tests, so a hole and the leaf around it are read at one footprint.
///        **A literal at every call**, so the other reads compile as they were.
TexturePoint texturePoint(vec2 uv[3], vec2 bary, vec4 transform, SurfaceCone cone, float coneWidth, bool anisotropic)
{
    const vec2 corner0 = uv[0] * transform.xy + transform.zw;
    const vec2 corner1 = uv[1] * transform.xy + transform.zw;
    const vec2 corner2 = uv[2] * transform.xy + transform.zw;

    TexturePoint point;
    point.mAt = acrossTriangle(corner0, corner1, corner2, bary);
    point.mBase = coneBase(corner0, corner1, corner2, cone, coneWidth);
    point.mAcross = vec2(0.0);
    point.mAlong = vec2(0.0);

    // **One path whatever the lane has**: a ray with no cone, or a triangle with no area on the
    // surface or on the texture, comes out with no gradient at all, which is level nought — what
    // `coneBase` gives it as the finest.
    point.mAnisotropic = anisotropic;
    point.mResolved = point.mBase;
    if (anisotropic)
    {
        const vec2 second = corner1 - corner0;
        const vec2 third = corner2 - corner0;
        const float width = coneWidth * exp2(frame.mLevelBias);

        point.mAcross = (second * cone.mSecondSpread.x + third * cone.mThirdSpread.x) * width;
        point.mAlong = (second * cone.mSecondSpread.y + third * cone.mThirdSpread.y) * width;

        // **What the filter averages is the long axis by the level it reads at**: up to `mAnisotropy` taps
        // along the long axis, each as wide as the long axis over the taps or the short axis, whichever is
        // wider.
        const float major = max(length(point.mAcross), length(point.mAlong));
        const float minor = min(length(point.mAcross), length(point.mAlong));
        const float covered = max(minor, major / frame.mAnisotropy);
        point.mResolved = major > 0.0 ? 0.5 * log2(major * covered) : TEXTURE_FINEST_BASE;
    }

    return point;
}

/// What a triangle's three vertex normals spread over, as a sphere-mapped sheet's footprint reads it
/// (`spherePoint`): the cross of the unit tips' differences, its length doubling the tips' own triangle, or
/// no span where a tip has no length.
struct SheetSpan
{
    bool mSpanned;
    float mSpread;
};

/// `normal`'s span: the triangle's three vertex normals, in one basis and not yet unit.
///
/// **Unit, because what the three tips span is a solid angle on the sphere** and a stored normal is not one.
SheetSpan sheetSpanOf(const vec3 normal[3])
{
    const float shortest = min(min(dot(normal[0], normal[0]), dot(normal[1], normal[1])), dot(normal[2], normal[2]));
    const vec3 tip = normalize(normal[0]);
    const vec3 spread = cross(normalize(normal[1]) - tip, normalize(normal[2]) - tip);
    return SheetSpan(shortest > 1e-8, length(spread));
}

/// Where a sphere-mapped sheet is read, and how coarse a level the ray's cone can tell apart there.
///
/// **The sheet is parameterised by the reflection, so its footprint is the normal's and not the mesh's.** The
/// two share nothing but the ray, so a `TexturePoint` built for the mesh's own coordinates is wrong by any
/// amount: it blurs a flat blade, whose sheet coordinate does not move at all, and aliases the streaks on a
/// curve that sweeps them.
///
/// **The ratio is closed form and not an estimate.** The sphere map `r.xy / (2 sqrt(2 + 2 r.z))` is Lambert's
/// azimuthal equal-area projection over four, so it carries solid angle to sheet area at exactly one
/// sixteenth, everywhere. Reflecting about a normal carries solid angle by `4 cos`, for the angle between the
/// ray and the shading normal the sheet is reflected about, and not the plane's `SurfaceCone::mFacing`, which
/// is a different question.
///
/// **Solid angle is rotation invariant, so the normals may stand in any basis a placement rotates them
/// into**: the world's, as `resolve` carries them off the hit (`Hit::mShading` and its turns), or the mesh's
/// own, as a crossing in the media fetches them, which has no object-to-world matrix. A placement scaled
/// unevenly would move the span, the assumption the tree already makes of a normal (`Hit::mShading` comes
/// through the same matrix rather than its inverse transpose).
///
/// **What this leaves out is the ray's own turn across the triangle**, which moves the reflection as much as
/// the normal does.
///
/// @param span what the triangle's three vertex normals spread over (`sheetSpanOf`).
/// @param shading where the hit's own normal points, in the caller's basis and unit.
/// @param direction the ray, in the caller's basis and unit.
TexturePoint spherePoint(SheetSpan span, vec3 shading, vec3 direction, SurfaceCone cone, float coneWidth)
{
    const vec3 r = reflect(direction, shading);
    // Floored: a reflection straight down the basis' -z has no length here and divided nought by nought. It reads
    // the sheet's centre, where the limit is a point of the rim no direction picks: one direction, of no measure.
    const float m = max(2.0 * sqrt(r.x * r.x + r.y * r.y + (r.z + 1.0) * (r.z + 1.0)), 1e-6);
    const vec2 at = r.xy / m + 0.5;
    if (!span.mSpanned)
        return TexturePoint(at, TEXTURE_FINEST_BASE, vec2(0.0), vec2(0.0), false, TEXTURE_FINEST_BASE);

    // Doubled, as `coneBaseOf` takes it: the tips' own triangle is half this cross, the solid angle
    // the reflections span is `4 cos` of that, and a sixteenth of it is sheet area.
    const float sheetArea = 0.25 * abs(dot(direction, shading)) * span.mSpread;

    const float base = coneBaseOf(sheetArea, cone, coneWidth);
    return TexturePoint(at, base, vec2(0.0), vec2(0.0), false, base);
}

/// The mip of texture `slot` a read whose cone comes to `base` on its sheet resolves (`TexturePoint::mBase`,
/// `mResolved`): the one formula for a map's read, a normal map's lost slopes and a relief's march.
///
/// **The texture's own term is a load and not a header read**: the texel count is one word per slot for the
/// life of the slot, written by the array's owner beside the descriptor (`GpuTables::mTextureTexels`), where
/// `textureSize` asked the driver on every sample. The logarithm stays here, over the same integer, so no
/// level moves.
///
/// **The early answer is a read and not an arithmetic saving**: `passageAsk` says why a shadow ray takes level
/// zero, and what it saves is the load this makes; on a shadow ray the width is a literal nought and the test
/// folds.
float levelOf(uint slot, float base)
{
    if (base <= TEXTURE_FINEST_BASE)
        return 0.0;

    return base + 0.5 * log2(float(textureTexelsAt(slot)));
}

/// Which mip one texture on that sheet should be read from.
float coneLod(uint slot, TexturePoint point)
{
    return levelOf(slot, point.mBase);
}

/// How far a normal map's `height` shifts a texture point toward the eye, `eye` being the way to the eye in the
/// relief's frame (`ReliefFrame`): `PARALLAX_SCALE`'s shift, the rasterizer's own.
///
/// **With offset limiting, as the rasterizer's form has it**: linear in the eye's lean, where dividing by
/// the eye's height would slide a texture off a surface met at grazing.
vec2 parallaxShift(vec3 eye, float height)
{
    return eye.xy * (height * PARALLAX_SCALE + PARALLAX_BIAS);
}

/// The texel of texture `slot` a hit landed on, read at the level its cone can resolve: a diffuse map's, and
/// every map's read on its sheet.
vec4 sampleAt(uint slot, TexturePoint point)
{
    if (point.mAnisotropic)
        return textureGrad(TEXTURE_ALONG(sceneTexels(), slot), point.mAt, point.mAcross, point.mAlong);

    return textureLod(TEXTURE(sceneTexels(), slot), point.mAt, coneLod(slot, point));
}

/// A tangent-space normal off a normal map, read at the level its cone can resolve and decoded as
/// `decodeNormal` says, not unit — the frame it is carried through is normalised after.
vec3 sampleNormalMap(uint slot, TexturePoint point)
{
    return decodeNormal(sampleAt(slot, point).rgb);
}

/// The slope variance a normal map's level has lost under the cone that reads it: its spread
/// (`NormalSpreadPass`), at the level `sampleNormalMap`'s read resolves (`TexturePoint::mResolved`), which
/// is what `widenedRoughness` takes.
float normalMapSlopes(uint slot, TexturePoint point)
{
    const float level = levelOf(slot, point.mResolved);
    const float lost = textureLod(COMPANION(sceneTexels(), slot), point.mAt, max(level - 1.0, 0.0)).r;
    const float roughness = lost * clamp(level, 0.0, 1.0);

    return roughness * roughness * roughness * roughness;
}


/// How much of a terrain layer shows at `uv`, from the scene's grid of weights — `maskWeightIn`.
float maskWeight(GpuLayer layer, vec2 uv)
{
    return maskWeightIn(layer, uv, MaskTable(frame.mTables.mMasks));
}

/// The heights a material's relief spans (`GpuMaterial::mRelief`), as its normal map's alpha reads them:
/// the lowest in `x` and the highest in `y`.
vec2 reliefBoundsOf(uint packed)
{
    return vec2(float(packed & 0xffu), float((packed >> 8u) & 0xffu)) / 255.0;
}

/// The level of normal map `slot` the reads at `point` resolve, nought at the finest: what a march through
/// its relief counts its texels at (`reliefToward`, `reliefLit`).
float reliefLevelOf(uint slot, TexturePoint point)
{
    return max(levelOf(slot, point.mResolved), 0.0);
}

/// A march through a relief's heights along a way that leans off its sheet, set up: how far the way leans and
/// rises, how many texels it crosses sideways inside the heights' span at the level its reads resolve (under one,
/// there is nothing to march), and the walk that makes of it: its steps, the level they read, the step along the
/// sheet a unit of height and the height a step.
///
/// **One set-up for the eye's march and a light's** (`reliefToward`, `reliefLit`), which follow one rule: as many
/// steps as the texels the way crosses, up to `RELIEF_STEPS`, and past it a coarser level, so a step stays one
/// texel of the level it reads.
struct ReliefMarch
{
    float mLean;
    float mRise;
    float mCrossed;
    float mSteps;
    float mRead;
    vec2 mAlong;
    float mStep;
};

/// @param way the way marched, in the relief's frame, its `z` over nought.
/// @param depth the heights' span, over nought.
/// @param side the map's texels along a side, the root of its count.
/// @param level the level the hit's reads resolve (`reliefLevelOf`).
ReliefMarch marchOf(vec3 way, float depth, float side, float level)
{
    const float lean = length(way.xy);
    const float rise = max(way.z, lean * depth);
    const float crossed = lean / rise * depth * side * exp2(-level);
    const float steps = min(ceil(crossed), RELIEF_STEPS);
    return ReliefMarch(
        lean, rise, crossed, steps, level + max(log2(crossed / RELIEF_STEPS), 0.0), way.xy / rise, depth / steps);
}

/// The most normal maps a march sums the heights of (`ReliefMaps`): the layers of a ground stack that show
/// at a hit, past which the rest stand at the middle height. Ground blends two or three at a point.
const uint RELIEF_LAYERS = 4u;

/// The heights a march goes through (`reliefToward`): a surface's one normal map, or a stack's layers that
/// show at the hit, each by the share of the stack it shows, beside the share of the layers with no height,
/// which stand at the middle height. The shares sum to one. **One sheet for all of them**: every layer of a
/// chunk is laid by one transform (`Rtx::GroundReader`), so one point names a texel of each.
///
/// **Vectors and not arrays, and every index a constant**: an array indexed by a count the hit decides is
/// local memory on NVIDIA's compiler, which spilled the direct stage and the landing's by 32 bytes a lane.
struct ReliefMaps
{
    uint mCount;
    uvec4 mSlots;
    vec4 mShares;
    float mFlat;
};

/// A surface's one normal map, `slot`, whole.
ReliefMaps reliefMapOf(uint slot)
{
    return ReliefMaps(1u, uvec4(slot, NO_TEXTURE, NO_TEXTURE, NO_TEXTURE), vec4(1.0, 0.0, 0.0, 0.0), 0.0);
}

/// `maps` with `slot` taken in at `share`, where it has room: each place compared against the count, so no
/// index is the count's.
void takeReliefMap(inout ReliefMaps maps, uint slot, float share)
{
    [[unroll]] for (uint place = 0u; place < RELIEF_LAYERS; ++place)
        if (place == maps.mCount)
        {
            maps.mSlots[place] = slot;
            maps.mShares[place] = share;
        }
    ++maps.mCount;
}

/// The height `maps` sum to at `at`, read at `level`.
float reliefHeightAt(ReliefMaps maps, vec2 at, float level)
{
    float height = 0.5 * maps.mFlat;
    [[unroll]] for (uint place = 0u; place < RELIEF_LAYERS; ++place)
        if (place < maps.mCount)
            height += maps.mShares[place] * textureLod(TEXTURE(sceneTexels(), maps.mSlots[place]), at, level).a;
    return height;
}

/// How far toward the eye a hit's relief shows its texture, in the texture's own units along the eye's
/// lean, in `x`: the texel the eye sees stands at `point.mAt + eye.xy * reliefToward(...).x`. And in `y` the
/// march's own share of it, past the shift's, which stands a point along the eye's ray and nought where the
/// march took no step: the shift moves the texture and stands it at no depth.
///
/// **The relief OpenMW states, marched** (Tatarchuk 2006): a height `h` stands `h * PARALLAX_SCALE +
/// PARALLAX_BIAS` over the triangle in the relief's frame (`ReliefFrame`), in the texture's units, so the mean height the
/// replacers paint stands on it. The eye's ray enters at the highest height and is walked down in even steps
/// to the lowest; the first step under the height ends it, and the root is found in float on the line through
/// the last two heights, which joins the filtered bytes without a step's stairs.
///
/// **The steps follow the ray's cone**: as many as the texels the ray crosses sideways inside the bounds, at
/// the level the hit's reads resolve, up to `RELIEF_STEPS`; past it a coarser level, so a step stays one texel
/// of the level it reads. **Under one texel, the shift** (`parallaxShift`), which the march comes to where
/// nothing it crosses tells one texel from another, so a far surface keeps the picture and the cost it had;
/// between one texel and two the two are mixed, so no ring stands where the march begins (Tatarchuk's
/// threshold blend). A face the eye meets from behind its frame takes the shift.
///
/// **Held to one side of the texture**: the eye's rise over the sheet is taken at least as high as a crossing
/// of the whole relief over one side needs, since past it the texture repeats and the march would read a tile
/// it does not stand over.
///
/// @param maps the normal maps whose alpha is the height, the first of which the march counts its texels
///        at.
/// @param bounds the lowest and the highest height they hold (`reliefBoundsOf`).
/// @param eye the way to the eye in the relief's frame, as `parallaxShift` takes it.
/// @param height their height at the hit, read as the shift reads it.
vec2 reliefToward(ReliefMaps maps, vec2 bounds, TexturePoint point, vec3 eye, float height)
{
    const uint slot = maps.mSlots[0];
    const float shift = height * PARALLAX_SCALE + PARALLAX_BIAS;
    const float top = bounds.y * PARALLAX_SCALE + PARALLAX_BIAS;
    const float bottom = bounds.x * PARALLAX_SCALE + PARALLAX_BIAS;
    const float depth = top - bottom;
    if (!(eye.z > 0.0) || !(depth > 0.0))
        return vec2(shift, 0.0);

    const ReliefMarch march
        = marchOf(eye, depth, sqrt(float(textureTexelsAt(slot))), reliefLevelOf(slot, point));
    if (!(march.mCrossed > 1.0))
        return vec2(shift, 0.0);

    // **What a step stands under, in float**: the first that is under the height ends the walk, and the
    // one before it was over, by `over`. A walk that ends under none stands on the lowest height.
    float met = bottom;
    float over = 0.0;
    const uint count = uint(march.mSteps);
    for (uint at = 0u; at <= count; ++at)
    {
        const float elevation = top - float(at) * march.mStep;
        const float stands
            = reliefHeightAt(maps, point.mAt + march.mAlong * elevation, march.mRead) * PARALLAX_SCALE + PARALLAX_BIAS;
        const float gap = elevation - stands;
        if (!(gap > 0.0))
        {
            met = at == 0u ? elevation : elevation - march.mStep * gap / (over - gap);
            break;
        }
        over = gap;
    }

    const float marched = clamp(march.mCrossed - 1.0, 0.0, 1.0);
    return vec2(mix(shift, met / march.mRise, marched), marched * (met / march.mRise));
}

/// How much farther along the ray than the triangle a march's texel stands, in the world (`storedMotionOf`):
/// `marched`, the march's own share (`reliefToward`'s `y`) in the units of the sheet `transform` lays, carried by
/// the sheet's world length of one (`worldPerSheetOf`), which the relief's frame is measured in, so the point
/// stands where the march found its texel (`ReliefFrame`).
float reliefDepthOf(vec2 uv[3], vec4 transform, float area, float marched)
{
    return -marched * worldPerSheetOf(uv, transform, area);
}

/// Where a hit's relief showed the eye its texel, for a march from there toward a light (`reliefLit`): the
/// normal map, or `NO_TEXTURE` where the surface has no relief; the texel, past the march; the heights the
/// map spans (`reliefBoundsOf`); the relief's frame, as `reliefToward` was handed the eye in it; and the level
/// its reads resolve (`reliefLevelOf`).
struct ReliefSite
{
    uint mMap;
    vec2 mAt;
    vec2 mBounds;
    ReliefFrame mFrame;
    float mLevel;
};

ReliefSite noReliefSite()
{
    return ReliefSite(
        NO_TEXTURE, vec2(0.0), vec2(0.0), ReliefFrame(vec3(0.0), vec3(0.0), vec3(0.0, 0.0, 1.0)), 0.0);
}

/// How much of each of three lights lights the texel `site` showed the eye, past the relief between: a march
/// a light from the height that texel stands at up along the light, through the map's heights to its highest.
///
/// **Soft, by the light's own size** (Tatarchuk 2006's approximate soft shadow, with the light's width): at
/// each step a height over the light's ray is weighed against how wide the light's cone has opened there
/// (`spread` times the distance from the texel) and takes the light away in a line, all of it where the height
/// stands the cone's whole width over the ray. **Only what stands over the ray**, as Remix's
/// `pomSampleVisibility` counts it, so flat ground lights itself whole. **A texel of the level the march
/// reads is the narrowest width**, since the heights are filtered over it and a sharper shadow would be the
/// filter's stairs. The least of the steps is the answer.
///
/// **The march's own rules, the eye's level among them**: as many steps as the texels the light's ray crosses
/// sideways, up to `RELIEF_STEPS`, and none where it crosses under one, which lights the texel whole; so does
/// a light under the map's plane, where the cosine already takes the light away.
///
/// **A surface's three lights by one march's code, and the texel's own height read once**: the direct stage
/// asks its sky's source and each stratum's held lamp (`solidLightOf`), and a march written a light stood in
/// the kernel three times over with the height it starts from fetched in each.
///
/// @param towards a light a column, unit, toward it, or nought for a light not asked, which is lit whole.
/// @param spreads the sine of half the angle each subtends: the sky source's limb, a lamp's radius over its
///        distance.
vec3 reliefLit(ReliefSite site, mat3 towards, vec3 spreads)
{
    const float top = site.mBounds.y * PARALLAX_SCALE + PARALLAX_BIAS;
    const float start = textureLod(TEXTURE(sceneTexels(), site.mMap), site.mAt, site.mLevel).a * PARALLAX_SCALE
        + PARALLAX_BIAS;
    const float depth = top - start;
    const float side = sqrt(float(textureTexelsAt(site.mMap)));

    vec3 lit = vec3(1.0);
    [[dont_unroll]] for (uint which = 0u; which < 3u; ++which)
    {
        const vec3 light = onSheet(site.mFrame, towards[which]);
        if (!(light.z > 0.0) || !(depth > 0.0))
            continue;

        const ReliefMarch march = marchOf(light, depth, side, site.mLevel);
        if (!(march.mCrossed > 1.0))
            continue;

        const float span = sqrt(march.mLean * march.mLean + march.mRise * march.mRise);
        const float texel = exp2(march.mRead) / side;

        // What a height over the ray is across it, and how fast the light's cone opens up the ray: a
        // march's, and so divided once and not a step.
        const float across = march.mLean / span;
        const float opening = span / march.mRise * spreads[which];

        float least = 1.0;
        const uint count = uint(march.mSteps);
        for (uint at = 1u; at <= count; ++at)
        {
            const float risen = float(at) * march.mStep;
            const float stands
                = textureLod(TEXTURE(sceneTexels(), site.mMap), site.mAt + march.mAlong * risen, march.mRead).a
                    * PARALLAX_SCALE
                + PARALLAX_BIAS;
            const float over = (stands - (start + risen)) * across;
            const float width = max(risen * opening, texel);
            least = min(least, clamp(1.0 - over / (2.0 * width), 0.0, 1.0));
        }
        lit[which] = least;
    }

    return lit;
}

#endif
