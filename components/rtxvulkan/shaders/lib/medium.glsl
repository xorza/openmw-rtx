#ifndef OPENMW_COMPONENTS_RTXVULKAN_SHADERS_LIB_MEDIUM_GLSL
#define OPENMW_COMPONENTS_RTXVULKAN_SHADERS_LIB_MEDIUM_GLSL

// The shells of a cloud the content modelled as geometry, gathered along the eye's ray as one medium rather
// than met one surface at a time.
//
// **What this is for.** `meshes/f/active_blight_large.nif` is eleven alpha shells over one another and
// neither of its textures holds an opaque texel, so peeling the nearest and painting the next as opaque draws
// a flat red sheet.
//
// **One traversal for the whole stack.** The eye's own ray walks past every medium (`candidateStops` decides
// that) and commits the mountain behind the cloud; this walk gathers what stands in front of it, on a mask no
// other instance carries. Re-tracing per layer is an order of magnitude dearer (Anagnostou).
//
// **Thickness rather than coverage** is Umenhoffer and Szirmay-Kalos's, whose spherical billboards measure
// how much medium a ray crosses rather than how much of a pixel a card fills:
// https://www.semanticscholar.org/paper/7a249dbd873f02248eecc3ebf811b71ea5e90277
//
// **Order-independent, because there is no order to be had.** Candidates arrive in whatever order the
// structure hands them over, so they are composited by what they mean: the exact total coverage
// `1 - prod(1 - a)`, the coverage-weighted mean colour at the coverage-weighted depth, exact for one shell
// and for any number of one colour, which is what a cloud is.

#include "colour.h"
#include "look.h"
#include "scene.h"
#include "bindings.glsl"
#include "fog.glsl"
#include "frame.glsl"
#include "geometry.glsl"
#include "share.glsl"
// A medium is lit the way a puff of smoke is and fills the layer a puff of smoke fills — `puffLight`
// and `PuffLayer` are the one place each of those is said, and this walk is the second caller.
#include "puff.glsl"
#include "texturing.glsl"
#include "traversal.glsl"

/// What one crossing of a shell hides, out of what its texture painted.
///
/// **A texel says what one crossing square to the shell takes**, so a slanted crossing goes `1/cos` as far
/// through the same slab — which is `paintedOver` with a secant for its count.
///
/// @param facing how square the ray is to the shell, `|dot(normal, direction)|`.
float mediumCrossing(float painted, float facing)
{
    return paintedOver(painted, 1.0 / max(facing, 1.0 / MEDIUM_GRAZE_LIMIT));
}

/// One crossing of a walk that confirms nothing, read down to what the walk weighs it by: the rows
/// the candidate names, the corners of its triangle and where between them the walk crossed, the
/// cone the texel was read through, and the texel there, its dark map's with it.
struct Crossing
{
    GpuInstance mInstance;
    GpuMaterial mMaterial;
    uvec3 mCorner;
    vec2 mBary;
    SurfaceCone mCone;
    float mConeWidth;
    vec4 mTexel;
};

/// The crossing a candidate names.
///
/// @param coneWidth how wide the ray's cone is at the crossing, which picks the texel's level.
Crossing crossingOf(Candidate candidate, TriangleEdges edges, vec3 direction, float coneWidth)
{
    Crossing crossing;
    crossing.mInstance = instanceAt(candidate.mInstance);
    crossing.mMaterial = materialAt(crossing.mInstance.mMaterial);
    const GpuMesh mesh = meshAt(crossing.mInstance.mMesh);
    crossing.mCorner = triangleCorners(mesh, candidate.mPrimitive);
    crossing.mBary = candidate.mBary;
    crossing.mCone = surfaceConeAt(edges, direction);
    crossing.mConeWidth = coneWidth;

    const TexturePoint point = candidatePoint(
        crossing.mCorner, crossing.mMaterial, crossing.mBary, crossing.mCone, coneWidth, false);

    // One path: an untextured shell names `TEXTURE_NEUTRAL`, whose one texel is white, and a shell
    // with a dark map and no base map shows its dark map, as the rockslide's dust does.
    crossing.mTexel = sampleDiffuse(crossing.mMaterial.mDiffuse, point)
        * darkAt(crossing.mMaterial, crossing.mInstance.mMaterial, mesh, crossing.mCorner, candidate.mBary, point,
            crossing.mCone, coneWidth, false);

    // And the detail and the decal maps past it, as `resolve` lays them, untinted: the walk tints the whole texel.
    if ((crossing.mMaterial.mFlags & MATERIAL_MOD_MAPS) != 0u)
        crossing.mTexel.rgb = laidColour(crossing.mTexel.rgb, vec3(1.0),
            laidMapsAt(crossing.mInstance.mMaterial, mesh, crossing.mCorner, candidate.mBary, point, crossing.mCone,
                coneWidth, false));
    return crossing;
}

/// How a walk of candidates weighs what it crosses: which class it is cast against, and what of a crossing
/// it reads, which follows from the class — `gatherRuleFor`.
struct GatherRule
{
    /// The one class the walk is cast against: `MASK_MEDIUM` or `MASK_ADDITIVE`.
    uint mMask;

    /// Whether a shell is thickened by the angle the ray crosses it at — `mediumCrossing` — or
    /// taken at its painted alpha, as a sheet that adds is.
    bool mThickens;

    /// Whether `MATERIAL_ADD_WHOLE` is honoured: a `ONE, ONE` sheet reads no alpha at all.
    bool mWholeAlpha;

    /// Whether the vertex colour selects the tint and the glow, as `resolve` reads it. A cloud
    /// takes its material's own; an effect's sheet takes what the content asked for.
    bool mVertexTint;

    /// Whether a crossing's sphere-mapped sheet is gathered — `sheetAt` — which a magic effect's
    /// sheet wears and no cloud in the game does.
    bool mSheets;

    /// Whether what the crossings let through is summed — `blockedBy` — which a layer that covers
    /// reports as its transmittance and a layer that adds has no use for.
    bool mBlocks;

    /// Whether this walk draws the picture, which is what decides the faces it is shown —
    /// `facingFor`. A sheet that adds is drawn. A medium is entered and left, and which face of a
    /// shell its winding names carries no meaning on that content.
    bool mDraws;
};

/// The rule of a walk cast against `mask`, `MASK_MEDIUM` or `MASK_ADDITIVE`: every other field is
/// the one choice between a layer that covers and a sheet that adds, stated once.
GatherRule gatherRuleFor(uint mask)
{
    const bool adds = mask == MASK_ADDITIVE;
    return GatherRule(mask, !adds, adds, adds, adds, !adds, adds);
}

/// What a walk gathered along a ray.
///
/// **In `sharePart`'s units, because the crossings arrive in the card's order** — `SHARE_UNIT` says what a
/// float sum taken in that order did to the frame hash.
struct Gathered
{
    /// The crossings' colour under their tint, and under their glow, each weighted by what it hid:
    /// a crossing's texture glows by its own glow, so the two are summed per crossing and lit apart.
    /// And their sheets, in light, which are added past the lighting and are lit by nothing.
    uvec3 mUnlit;
    uvec3 mGlowed;
    uvec3 mSheet;

    uint mCoverage;
    uint mCoveredAt;
    uint mBlocked;

    /// The plane of the crossing that hid the most, which is the one side the layer is given,
    /// how much it hid, how far off it was and which placement it was, by its key (`INSTANCE_KEY_BITS`).
    vec3 mCoveringNormal;
    float mCoveringAlpha;
    float mCoveringAt;
    uint mCovering;
};

/// Every surface of `rule.mMask` the eye crosses before `limit`, gathered.
///
/// **Nothing is ever confirmed here**: the walk runs to `limit` and keeps every crossing; the loop ends
/// because the candidates do.
///
/// **Order-independent, as the header says**: summed by coverage, colour and depth, exact for one crossing
/// and for any number of one colour.
///
/// @param limit how far the eye committed. Everything past it is behind a surface and hidden.
/// @param cone the pixel's own cone, so a distant crossing reads its texture at the level that
///        resolves it rather than at the finest one.
Gathered gatherAlong(vec3 origin, vec3 direction, float limit, Cone cone, GatherRule rule)
{
    Gathered gathered;
    gathered.mUnlit = uvec3(0u);
    gathered.mGlowed = uvec3(0u);
    gathered.mSheet = uvec3(0u);
    gathered.mCoverage = 0u;
    gathered.mCoveredAt = 0u;
    gathered.mBlocked = 0u;
    gathered.mCoveringNormal = vec3(0.0, 0.0, 1.0);
    gathered.mCoveringAlpha = 0.0;
    gathered.mCoveringAt = limit;
    gathered.mCovering = 0u;

    rayQueryEXT query;
    rayQueryInitializeEXT(query, sceneTop, facingFor(rule.mDraws), rule.mMask, origin, 0.0, direction, limit);

    while (rayQueryProceedEXT(query))
    {
        if (rayQueryGetIntersectionTypeEXT(query, false) != gl_RayQueryCandidateIntersectionTriangleEXT)
            continue;

        RTX_READ_CANDIDATE(query, candidate)
        TriangleEdges edges;
        RTX_READ_CANDIDATE_EDGES(query, edges)

        // **A class the camera does not draw is not there**, as `candidateStops` says of a medium
        // the shadow ray walks past: the walk's own mask says only medium or additive.
        if ((instanceAt(candidate.mInstance).mClass & frame.mRayMask) == 0u)
            continue;

        const float at = candidate.mAt;
        const vec3 crossed = cross(edges.mFirst, edges.mSecond);

        const Crossing crossing = crossingOf(candidate, edges, direction, cone.mWidth + cone.mSpread * at);
        const GpuMaterial material = crossing.mMaterial;
        const vec4 texel = crossing.mTexel;

        // **`sampledOpacity` and not the same arithmetic written again**, so that one surface cannot be
        // hazed two ways: this is the number a shadow ray asks of the same surface.
        const bool whole = rule.mWholeAlpha && (material.mFlags & MATERIAL_ADD_WHOLE) != 0u;
        const float painted = whole ? 1.0 : sampledOpacity(surfaceOpacity(crossing.mInstance, material), texel.a);
        if (!(painted > 0.0))
            continue;

        // Degenerate triangles carry no plane, and a crossing with no angle to it is taken square:
        // the plane is then the ray's own, and the dot below is one.
        const float area = length(crossed);
        const vec3 plane = area > 0.0 ? crossed / area : -direction;

        const float alpha = rule.mThickens ? mediumCrossing(painted, abs(dot(plane, direction))) : painted;

        // The vertex colour replaces the tint or the glow where the content asked and the rule reads it, as
        // `resolve` reads it, and the same two weights select without a branch.
        const TriangleColour colours = rule.mVertexTint ? triangleColour(crossing.mCorner, crossing.mBary)
                                                        : TriangleColour(vec3(1.0), vec3(1.0));
        const float tinted = rule.mVertexTint ? float((material.mFlags & MATERIAL_VERTEX_TINT) != 0u) : 0.0;
        const float glowing = rule.mVertexTint ? float((material.mFlags & MATERIAL_VERTEX_GLOW) != 0u) : 0.0;

        gathered.mUnlit = addShare(
            gathered.mUnlit, sharePart(texel.rgb * mix(material.mDiffuseColour, colours.mTint, tinted) * alpha));
        gathered.mGlowed = addShare(
            gathered.mGlowed, sharePart(texel.rgb * mix(material.mEmissiveColour, colours.mColour, glowing) * alpha));
        if (rule.mSheets)
        {
            // The surface's rule for the sheet, `resolve`'s: lit where the player asked for it.
            const vec3 shading = faceforward(plane, direction, plane);
            const GpuMesh mesh = meshAt(crossing.mInstance.mMesh);
            vec3 normal[3];
            triangleNormals(mesh, crossing.mCorner, normal);

            // Its bump and gloss maps read where `crossingOf` read its texel.
            SheetMaps maps = SheetMaps(vec2(0.0), vec3(1.0));
            if ((material.mFlags & MATERIAL_MOD_MAPS) != 0u && holdsTexture(material.mEnvironment))
            {
                const TexturePoint point = candidatePoint(
                    crossing.mCorner, material, crossing.mBary, crossing.mCone, crossing.mConeWidth, false);
                maps = sheetMapsAt(crossing.mInstance.mMaterial, mesh, crossing.mCorner, crossing.mBary, point,
                    crossing.mCone, crossing.mConeWidth, false);
            }
            const vec3 sheet
                = sheetAt(material, sheetSpanOf(normal), shading, direction, crossing.mCone, crossing.mConeWidth, maps)
                * alpha;
            const bool lit = frame.mLitEnvironmentMaps != 0u;
            gathered.mSheet = addShare(gathered.mSheet, sharePart(lit ? vec3(0.0) : sheet));
            gathered.mUnlit = addShare(gathered.mUnlit, sharePart(lit ? sheet / SUNLIT_WHITE : vec3(0.0)));
        }
        gathered.mCoverage = addShare(gathered.mCoverage, sharePart(alpha));
        gathered.mCoveredAt = addShare(gathered.mCoveredAt, sharePart(at / limit * alpha));
        if (rule.mBlocks)
            gathered.mBlocked = addShare(gathered.mBlocked, blockedBy(alpha));

        // **By what it hid and not by what it was lit by**: an unlit crossing decides the whole of what the
        // pixel shows. Coincident sheets are settled by their keys, which the order the placements arrived in
        // does not move as it moves their slots.
        const uint key = placementKeyOf(crossing.mInstance);
        const bool tied = alpha == gathered.mCoveringAlpha && alpha > 0.0
            && (at < gathered.mCoveringAt || (at == gathered.mCoveringAt && key < gathered.mCovering));
        if (alpha > gathered.mCoveringAlpha || tied)
        {
            gathered.mCoveringAlpha = alpha;
            gathered.mCoveringNormal = plane;
            gathered.mCoveringAt = at;
            gathered.mCovering = key;
        }
    }

    return gathered;
}

/// Where a gathered layer stands, what lights it there, and what the air in front of it leaves.
///
/// **One light answer for the layer and not one per crossing**: the one point the crossings came to is lit
/// once, out of the froxel the air's own volume already filled (`puffLight` says what that reads).
///
/// **The air in front of it is the volume's**, `fogAlong`'s, which the geometry behind the layer is charged
/// and the composite lays the haze in front of it from: one estimator for one stretch of air, so a cloud and
/// the mountain behind it fade at one rate.
///
/// **The side the layer shows, off the crossing that hid the most of the pixel**, turned to face the eye:
/// a shell is met from either face and the winding means nothing on this content.
struct GatheredLight
{
    /// How far along the ray the layer stood, coverage-weighted.
    float mSeen;

    /// What the air in front of it leaves.
    float mReaching;

    /// What lights it there, per unit of albedo.
    vec3 mLight;
};

GatheredLight gatheredLight(uvec2 pixel, vec3 origin, vec3 direction, float limit, Gathered gathered)
{
    GatheredLight lit;
    lit.mSeen = float(gathered.mCoveredAt) / float(gathered.mCoverage) * limit;
    lit.mReaching = fogAlong(pixel, WorldRay(origin, direction), lit.mSeen).w;

    const vec3 normal = faceforward(gathered.mCoveringNormal, direction, gathered.mCoveringNormal);
    lit.mLight = puffLight(pixel, direction, lit.mSeen, ballPuff(normal, smokeThrow(direction)));

    return lit;
}

/// Every medium the eye crosses before `limit`, composited into one layer.
PuffLayer mediumAlong(uvec2 pixel, vec3 origin, vec3 direction, float limit, Cone cone)
{
    PuffLayer layer = noPuffs();

    const Gathered gathered
        = gatherAlong(origin, direction, limit, cone, gatherRuleFor(MASK_MEDIUM));
    if (gathered.mCoverage == 0u)
        return layer;

    layer.mTransmittance = throughBlocked(gathered.mBlocked);

    const GatheredLight lit = gatheredLight(pixel, origin, direction, limit, gathered);

    // The unit cancels in a ratio of two sums, so neither is scaled back. The glow is a layer's
    // (`LAYER_GLOW_INTENSITY`), as a pane's is.
    layer.mColour
        = (vec3(gathered.mUnlit) * lit.mLight + vec3(gathered.mGlowed) * LAYER_GLOW_INTENSITY) / float(gathered.mCoverage)
        * lit.mReaching;
    layer.mCoveredAt = lit.mSeen;
    layer.mWeight = float(gathered.mCoverage) / SHARE_UNIT;

    return layer;
}

/// What every additive surface the eye crosses before `limit` adds to the pixel, lit once where they stand
/// — `PuffLayer::mAdded`'s share from the meshes.
///
/// **A magic effect's sheet is a flame with triangles.** The rasterizer draws it `SRC_ALPHA, ONE` over
/// everything, unsorted and undenoised; here it carries `MASK_ADDITIVE` and nothing else, so no shading ray
/// meets it and this one walk gathers it, never through the denoiser.
///
/// **Each crossing is what its material states, times its alpha**: the texture's colour under the tint the
/// vertex colour or the material gives it, and the material's glow (where the game's white ambient for an
/// effect landed, `Rtx::SurfaceDescription::mAmbientOverride`) in `EMISSIVE_INTENSITY`.

///
/// @param pixel the traced pixel, which names the froxel column the light is read from.
vec3 additiveAlong(uvec2 pixel, vec3 origin, vec3 direction, float limit, Cone cone)
{
    const Gathered gathered
        = gatherAlong(origin, direction, limit, cone, gatherRuleFor(MASK_ADDITIVE));
    if (gathered.mCoverage == 0u)
        return vec3(0.0);

    const GatheredLight lit = gatheredLight(pixel, origin, direction, limit, gathered);

    // `texel * alpha * (tint * light + glow)` summed over the crossings, which is the rasterizer's own
    // sum under the one light. The sheets are added past that, each by its own crossing's alpha, as
    // `objects.frag` adds `envMap` after its lighting.
    return (vec3(gathered.mUnlit) * lit.mLight + vec3(gathered.mGlowed) * EMISSIVE_INTENSITY + vec3(gathered.mSheet))
        / SHARE_UNIT * lit.mReaching;
}

#endif
