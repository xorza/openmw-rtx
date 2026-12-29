#ifndef OPENMW_COMPONENTS_RTXVULKAN_SHADERS_LIB_TRAVERSAL_GLSL
#define OPENMW_COMPONENTS_RTXVULKAN_SHADERS_LIB_TRAVERSAL_GLSL

// Traversal: a ray's query of the scene, the layers it crosses, the asks a stage traces at its turns and what
// each lets through, and what a ray found resolved (`resolveAsked`, off `surface.glsl`).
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
#include "surface.glsl"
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
///
/// **Read without asking its type**: every geometry of a structure is triangles (`describeTriangles`), and the
/// question asked of each candidate cost NVIDIA's direct stage up to a twentieth of itself
/// (`docs/research/2026-12-29-gpu-pipeline.md`).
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
    const float painted = sampleAt(material.mDiffuse, point).a;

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

/// A ray in the world: where it leaves from and which way it goes, unit. `Ray` in `camera.h` is a
/// pixel's ray relative to the eye; this is one any shader traces from anywhere.
struct WorldRay
{
    vec3 mFrom;
    vec3 mAlong;
};

/// One traversal, of any kind this file asks for — `passageAsk`, `surfaceWithin` and `traceAsk` — as a
/// request: the flags, mask and limits `rayQueryInitializeEXT` takes, and how its candidate loop meets a
/// surface (`candidateStops`).
struct SceneQuery
{
    WorldRay mRay;
    float mTmin;
    float mTmax;
    uint mFlags;
    uint mMask;
    uint mMeet;

    /// The ray's cone where it starts, which a candidate's width and the hit's footprint open from
    /// (`footprintOf`): nought and nought for a ray that carries none, every shadow ray.
    Cone mCone;

    /// Whether what it meets is read at the eye's detail (`resolveAsked`, `candidateStops`).
    bool mDetailed;

    /// Whether a soft edge is cut at the eye's draw (`softEdgeDither`) and not at its middle: the
    /// eye's own rays, which the pixel's draw dithers a frame at a time. `mDitherKey` is the pixel's
    /// key with `SEED_SOFT_EDGE`.
    bool mDithered;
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
    rayQueryInitializeEXT(
        query, sceneTop, asked.mFlags, asked.mMask, asked.mRay.mFrom, asked.mTmin, asked.mRay.mAlong, asked.mTmax);

    const uint rayKey = asked.mMeet == MEET_BY_CHANCE ? rayKeyOf(asked.mRay.mFrom, asked.mRay.mAlong) : 0u;

    uint blocked = 0u;
    while (rayQueryProceedEXT(query))
    {
        RTX_READ_CANDIDATE(query, candidate)
        const float coneWidth = asked.mCone.mWidth + asked.mCone.mSpread * candidate.mAt;

        // **A branch, measured**: a shadow ray has no cone and reads no edges.
        TriangleEdges edges = TriangleEdges(vec3(0.0), vec3(0.0));
        if (coneWidth > 0.0)
            RTX_READ_CANDIDATE_EDGES(query, edges)
        const float dither = asked.mDithered ? softEdgeDither(asked.mDitherKey, candidate) : 1.0;
        bool seenThrough;
        if (candidateStops(candidate, edges, asked.mRay.mAlong, coneWidth, asked.mMeet, asked.mDetailed, dither,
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
        query, sceneTop, asked.mFlags, asked.mMask, asked.mRay.mFrom, asked.mTmin, asked.mRay.mAlong, asked.mTmax);

    Layers layers = noLayers();
    float letGo = LAYER_NONE_AT;
    uint blocked = 0u;
    while (rayQueryProceedEXT(query))
    {
        RTX_READ_CANDIDATE(query, candidate)
        const float coneWidth = asked.mCone.mWidth + asked.mCone.mSpread * candidate.mAt;
        TriangleEdges edges = TriangleEdges(vec3(0.0), vec3(0.0));
        if (coneWidth > 0.0)
            RTX_READ_CANDIDATE_EDGES(query, edges)
        const float dither = asked.mDithered ? softEdgeDither(asked.mDitherKey, candidate) : 1.0;
        bool seenThrough;
        if (!candidateStops(candidate, edges, asked.mRay.mAlong, coneWidth, MEET_AS_SOLID, asked.mDetailed, dither,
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
    return RayAsk(false,
        SceneQuery(WorldRay(vec3(0.0), vec3(0.0, 0.0, 1.0)), 0.0, 0.0, 0u, 0u, 0u, Cone(0.0, 0.0), false, false, 0u));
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

/// How wide `asked`'s cone was where it met what `met` holds.
float footprintOf(SceneQuery asked, SceneAnswer met)
{
    return asked.mCone.mWidth + asked.mCone.mSpread * met.mDistance;
}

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
    const HitPlace place = placeOf(corners, met.mBary, toWorldOf(placement), toObjectOf(placement));
    return PlacedHit(true, place.mPosition, place.mRounding, footprintOf(asked, met), met.mDistance);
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
    return rayOf(SceneQuery(WorldRay(from, towards), 0.0, distance,
        (nearest ? gl_RayFlagsNoneEXT : gl_RayFlagsTerminateOnFirstHitEXT) | faces,
        solidMask(frame.mRayMask) | MASK_MEDIUM, MEET_WALK_PAST, Cone(0.0, 0.0), false, false, 0u));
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
    return SceneQuery(
        ray, tmin, reach, facingFor(rule.mDraws), rule.mMask, rule.mMeet, cone, rule.mDraws, false, 0u);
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
    const SurfaceCone cone = surfaceConeAt(hit.mEdges, asked.mRay.mAlong);
    const bool detailed = asked.mDetailed;
    vec2 uv[3];
    triangleUvs(hit.mCorner, uv);
    // **The eye in the relief's frame made ahead of the sheet's point**, which the shift takes: the frame reads the
    // cone's two gradients and the hit's normal, and made past the point they stood through its arithmetic, where the
    // eye's stage peaks, a wave of it with a relief on RADV (`docs/research/2026-12-03-resolve-order-registers.md`).
    const bool shifted
        = readsNormalMap(hit, material, detailed, NORMAL_MAP_MARCHES) && (material.mFlags & MATERIAL_PARALLAX) != 0u;
    vec3 eye = vec3(0.0);
    if (shifted)
        eye = onSheet(reliefFrameOf(uv, material.mTextureTransform, cone, plane, carriedNormalOf(hit, plane)),
            -asked.mRay.mAlong);
    TexturePoint point = texturePoint(uv, hit.mBary, material.mTextureTransform, cone, hit.mFootprint, detailed);
    if (shifted)
        shiftToRelief(point, hit, material, eye, reliefBoundsOf(material.mRelief), NORMAL_MAP_MARCHES);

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
    return rayOf(
        SceneQuery(ray, tmin, frame.mReach, facingFor(draws), mask, MEET_BY_CHANCE, cone, draws, false, 0u));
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

    return resolve(hit, asked.mRay.mFrom, asked.mRay.mAlong, asked.mDetailed, NORMAL_MAP_MARCHES);
}

#endif
