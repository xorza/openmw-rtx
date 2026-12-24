#ifndef OPENMW_COMPONENTS_RTXVULKAN_SHADERS_LIB_PATHEND_GLSL
#define OPENMW_COMPONENTS_RTXVULKAN_SHADERS_LIB_PATHEND_GLSL

// The light at a path's end, composed: the gather's sources under one ray each, the fill under an occlusion ray
// of its own, and what a see-through layer makes of them.

#include "brdf.h"
#include "camera.h"
#include "colour.h"
#include "look.h"
#include "scene.h"
#include "bindings.glsl"
#include "frame.glsl"
#include "gather.glsl"
#include "gloss.glsl"
#include "lights.glsl"
#include "random.glsl"
#include "records.glsl"
#include "response.glsl"
#include "traversal.glsl"
#include "underwater.glsl"

/// What terminates a path: the cell's own ambient, dimmed by whatever stands over the point.
///
/// **A stand-in for every bounce that is not being traced**, one level down from the one that is.
///
/// @param reaching how much of the ambient the point can see, out of `ambientAnswered`. It bites on
///        the whole of it and on both sides of a door: what a room changes is how far the ray looked
///        for the occluder, not whether the answer applies. One is what an asker with no hemisphere
///        to trace hands over.
vec3 pathEnd(vec3 position, float reaching)
{
    return frame.mAmbient * (daylightReaching(position) * reaching);
}

/// How much of the ambient a surface can see, as one cosine-weighted sample of its own hemisphere: the ray,
/// and what an answer to it is worth.
///
/// **The same integral the bounce already samples, one level further down.** What the eye's bounce ray landed
/// on was handed the whole ambient whatever stood over it, so a point in a hollow was lit as though nothing
/// did; this is the missing half, a visibility ray and not a bounce, since nothing is shaded at the far end.
///
/// **One sample, and it is binary** (`AMBIENT_EXTERIOR_RATE` of a sample out of doors): as noisy as a sample
/// can be, but it multiplies a term already carried by one and rides the same filter, and the estimator
/// stays unbiased at any rate.
///
/// **A sheet asks both faces**, by `sampledFace`: a leaf in the open sees the sky over its back at
/// `transmission` of its front, so what reaches it runs to `1 + transmission` of a solid's whole.
///
/// **A direction behind the surface's own triangle reaches nothing**, by `behindTheFace`: there is no ambient
/// inside a wall.
struct AmbientRay
{
    RayAsk mRay;

    /// What all the ray lets through is worth of the ambient: the sheet's `sampledFace` weight, over the rate
    /// out of doors. Nought with no ray, behind the face or past the rate.
    float mWorth;
};

/// The ambient's ray of nothing, worth nothing.
AmbientRay noAmbientRay()
{
    return AmbientRay(noRay(), 0.0);
}

/// @param normal the hemisphere's axis: a surface's shading normal, or nothing for a froxel of the air, which
///        has no side to face away from, so what stands over it is asked over the whole sphere.
/// @param plane the surface's own triangle, as `behindTheFace` takes it and as the ray leaves it
///        (`leaveSurface`): nought for a froxel, which starts where it is.
/// @param rounding how far `position` can stand off that triangle, `Surface::mRounding`.
AmbientRay ambientRayOf(vec3 position, vec3 normal, vec3 plane, float rounding, float transmission, uint seed)
{
    uint state = randomSeed(seed);
    const vec2 draw = vec2(randomNext(state), randomNext(state));

    float weight = 1.0;
    vec3 towards;
    if (dot(normal, normal) > 0.0)
    {
        const float face = sampledFace(transmission, transmission > 0.0 ? randomNext(state) : 0.0, weight);
        towards = cosineDirection(normal * face, draw);
        if (behindTheFace(towards, plane, face))
            return noAmbientRay();
    }
    else
        towards = sphereDirection(draw);

    // **How far to look for the occluder is what a room changes first.** In a room the ambient is the `AMBI`
    // fill, which stands for the room's own bounces, so a wall is not an occluder of it but the thing making
    // it, and a ray run to the walls comes back blocked everywhere and darkens every interior. What does
    // occlude it stands between a point and the room: a pillow over a sheet, a chest against a wall.
    if (!skyLights())
        return AmbientRay(
            ambientAsk(leaveSurface(position, plane * rounding, towards), towards, ROOM_FILL_REACH), weight);

    // Drawn last, so a solid's direction and a sheet's side are the numbers they were.
    if (randomNext(state) >= AMBIENT_EXTERIOR_RATE)
        return noAmbientRay();

    return AmbientRay(ambientAsk(leaveSurface(position, plane * rounding, towards), towards, frame.mReach),
        weight / AMBIENT_EXTERIOR_RATE);
}

/// How much of the ambient the point an `AmbientRay` left can see, from what its ray answered.
float ambientAnswered(AmbientRay ray, RayAnswer answered)
{
    return ray.mWorth * throughAnswered(answered);
}

/// What a see-through layer sends back, in the pieces the pane filter takes apart.
struct SeenPane
{
    /// What it glows with, which nothing drew: `seenGlowOf`.
    vec3 mGlow;

    /// What a path end drew for it, whole — `GatherRun`'s diffuse half by the albedo, and `pathEnd` under
    /// its one occlusion ray by the ambient albedo — and what its lobe reflects of that, which the kernel
    /// composes unfiltered (`PaneStack::mDrawn`).
    vec3 mDrawn;
    vec3 mSpecular;

    SurfaceResponse mResponse;
};

/// The rays a path's end waits on: its occlusion ray, and what its gather's are asked of at their turns
/// (`GatherRays`) — the sky's passage in its legs, and the held lamp's by its row of the light table,
/// `LAMP_LIST_NONE` where none was held. Any of them none, which lets everything through, as
/// `passageAnswered` answers an untraced ray.
struct PathEndRays
{
    RayAsk mAmbient;
    GatherRays mGather;
    uint mLamp;

    /// **One start for both of a path end's rays**, the sky's and the held lamp's, as a second point held through
    /// their traversals spilled the landing past its ceiling: the one of the two lifted less (`liftedToward`), so
    /// neither ray leaves past what stands over its facet, and the lamp's where the sky asks none.
    vec3 mLeaving;
};

/// What each of a path end's rays let through (`throughAnswered`): the sky's the product of its
/// legs', which is the joined passage's (`joinedPassage`), since an open half is one or nought.
struct PathEndSeen
{
    float mAmbient;
    float mSky;
    float mLamp;
};

/// A surface lit at the end of a path or in a stack the eye peels, before its rays are answered: the lights
/// a gather finds, and `pathEnd`, dimmed by one occlusion ray of its own, for the rest of the path.
///
/// **One statement of the tail the paths share**: the hit the eye's bounce found (`landing.comp`) and a layer
/// the eye looks through (`panes.comp`), with what was drawn kept apart from what was not, since the pane
/// filter averages the one over time and the glow is exact as it stands.
///
/// **The lights by the albedo and the fill by the ambient albedo**, as the rasterizer lights a fragment
/// `texture × (D × lit + A × ambient)`; `pathEnd` stands in for the ambient's place in that sum.
///
/// **Linear in what each ray lets through**, the gather being unsplit, so every term is worked out before
/// anything is traced (`pathEndSeenOf`) and only the terms and the rays stay live through the traversals
/// (`docs/architecture.md`, "A stage whose rays wait on no other's answer works out its light before the
/// first one").
///
/// **A pane is drawn at `AMBIENT_EXTERIOR_RATE`**, because the pane filter takes what it draws, as the glossy
/// filter takes what a lobe's path end draws at the same rate.
struct PathEndLight
{
    /// The fill per unit of what the occlusion ray let through: `pathEnd` by the ambient albedo.
    vec3 mFill;

    /// What the sky's source and the held lamp deliver per unit of what each one's ray let through:
    /// the diffuse half per unit albedo, net of the lobe's share, and the lobe whole.
    vec3 mSkyDiffuse;
    vec3 mSkySpecular;
    vec3 mLampDiffuse;
    vec3 mLampSpecular;

    PathEndRays mRays;
};

/// Stands the fill on `light` under an occlusion ray of its own.
///
/// @param seed the sequence the ray draws from, with the pixel's key: `SEED_AMBIENT_REACHING` says
///        why it is not the lamps'.
void addOccludedFill(inout PathEndLight light, Surface surface, uint seed)
{
    const AmbientRay ambientRay = ambientRayOf(
        surface.mPosition, surface.mNormal, surface.mGeometric, surface.mRounding, surface.mTransmission, seed);
    light.mFill
        = occludedAlbedo(surface, surface.mAmbientAlbedo) * pathEnd(surface.mPosition, ambientRay.mWorth);
    light.mRays.mAmbient = ambientRay.mRay;
}

/// The light at `surface`, a path's end, drawn for `pixel`, and no fill (`addOccludedFill`).
///
/// @param lamps the `SEED_` the lamp reservoir draws from with the pixel's key.
/// @param indirect the `SEED_` whether the gather runs is drawn from (`indirectGatherDrawn`).
/// @param path,flameWhite as `GatherRun` takes them.
PathEndLight pathEndLightOf(Surface surface, uvec2 pixel, uint lamps, uint indirect, uint path, float flameWhite)
{
    const uint key = pixelKey(pixel);
    PathEndLight light;

    light.mFill = vec3(0.0);
    light.mRays.mAmbient = noRay();
    light.mSkyDiffuse = vec3(0.0);
    light.mSkySpecular = vec3(0.0);
    light.mLampDiffuse = vec3(0.0);
    light.mLampSpecular = vec3(0.0);

    // **The rate drawn before anything else and out of a sequence of its own**: the ordering in
    // `startGather` is what keeps a lamp arriving in the next cell from moving the penumbra of the one
    // already there, and a draw taken from that sequence would move every one of them.
    GatherRun gather = gatherRunOf(key, lamps, path, false, flameWhite);
    light.mRays.mGather = gather.mRays;
    light.mRays.mLamp = LAMP_LIST_NONE;
    light.mRays.mLeaving = vec3(0.0);
    float rated = 1.0;
    if (path == PATH_INDIRECT && skyLights())
    {
        if (!indirectGatherDrawn(key, indirect))
            return light;

        rated = 1.0 / INDIRECT_LIGHT_RATE;
    }

    const Gloss gloss = glossOf(surface);
    startGather(gather, surface, gloss, pixel, noLampList());
    light.mRays.mGather = gather.mRays;
    if (gather.mRays.mSkyAsked)
    {
        light.mSkyDiffuse = (gather.mSky.mDiffuse - gather.mSky.mTaken) * rated;
        light.mSkySpecular = gather.mSky.mSpecular * rated;
    }

    // **The clamped sum scaled by the held lamp's estimate of how much of it got through**, and the lobe's
    // share off the diffuse half: clamped on that one-lamp estimate instead, every pixel the held lamp
    // outshone the darkening kept light the mean did not have, and the ground near a negative lamp came out
    // brighter than its own lamps leave it.
    const Reservoir kept = gather.mKept;
    const float held = heldShare(kept);
    const vec3 lampArriving = kept.mRadiance * held
        * (1.0 - min(gather.mDarkening / max(kept.mUnshadowed, vec3(1e-30)), vec3(1.0)));
    const vec3 lampTaken = gloss.mGlossy ? lampArriving * kept.mFresnel : vec3(0.0);
    light.mLampDiffuse = (lampArriving - lampTaken) * rated;
    light.mLampSpecular = (gloss.mGlossy ? kept.mSpecular * held : vec3(0.0)) * rated;
    light.mRays.mLamp = kept.mWeight > 0.0 ? kept.mLamp : LAMP_LIST_NONE;

    const vec3 position = surface.mPosition;
    const vec3 sky = gather.mRays.mSkyAsked ? skyLeaving(gather.mRays) : position;
    const bool lamped
        = kept.mWeight > 0.0 && (!gather.mRays.mSkyAsked || distance(kept.mFrom, position) < distance(sky, position));
    light.mRays.mLeaving = lamped ? kept.mFrom : sky;
    return light;
}

/// What `rays` let through, traced in a fixed order, a turn each, at one traversal site: none of
/// them waits on another's answer. The turn is the same in every lane, so which ray a turn traces is
/// a branch the whole warp takes, and a lane with no such ray waits out that one traversal.
///
/// **The gather's rays asked at their turns** (`GatherRays`), each of the draws its start took, read off
/// their sequence again: an unsplit gather's occluder need not be the nearest.
PathEndSeen pathEndSeenOf(PathEndRays rays)
{
    PathEndSeen seen = PathEndSeen(1.0, 1.0, 1.0);
    [[dont_unroll]] for (uint turn = 0u; turn < 4u; ++turn)
    {
        // **A turn's draws made in its branch**, off the sequence's start each time, and the sky's two legs asked
        // by one call: a turn reads one pair of the five numbers.
        uint state = randomSeed(rays.mGather.mSequence);
        RayAsk ask;
        if (turn == 0u)
            ask = rays.mAmbient;
        else if (turn != 3u)
            ask = skyLegAsk(rays.mGather, rays.mLeaving, hashedGatherDraws(state).mSun, turn == 2u);
        else if (rays.mLamp != LAMP_LIST_NONE)
            ask = lampRowAsk(
                rays.mLamp, rays.mLeaving, rays.mGather.mStep, hashedGatherDraws(state).mLamp, false);
        else
            ask = noRay();
        const float through = throughAnswered(answerAsked(ask));
        if (turn == 0u)
            seen.mAmbient = through;
        else if (turn == 3u)
            seen.mLamp = through;
        else
            seen.mSky *= through;
    }
    return seen;
}

/// The layer `surface` the eye peels at `pixel`, its light before its rays are answered: drawn as a
/// path's end with a lamp sequence of its own (`paneAmbientSeed`, `paneSeed`).
PathEndLight paneLightOf(Surface surface, uvec2 pixel, uint layer)
{
    PathEndLight light
        = pathEndLightOf(surface, pixel, paneSeed(layer), SEED_INDIRECT_LIGHT, PATH_SEEN, shownWhite());
    addOccludedFill(light, surface, pixelKey(pixel) + paneAmbientSeed(layer));
    return light;
}

/// The layer `light` lit, once its rays let `seen` through, and glowing with `glow` (`seenGlowOf`): taken ahead of
/// its rays, so the layer's glow is three numbers held through them and not the glows it is made of.
SeenPane seenPaneOf(Surface surface, vec3 glow, PathEndLight light, PathEndSeen seen)
{
    return SeenPane(glow,
        surface.mAlbedo * (light.mSkyDiffuse * seen.mSky + light.mLampDiffuse * seen.mLamp)
            + light.mFill * seen.mAmbient,
        light.mSkySpecular * seen.mSky + light.mLampSpecular * seen.mLamp, responseOf(surface, vec3(1.0)));
}

#endif
