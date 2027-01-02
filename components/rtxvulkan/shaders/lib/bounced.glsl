#ifndef OPENMW_COMPONENTS_RTXVULKAN_SHADERS_LIB_BOUNCED_GLSL
#define OPENMW_COMPONENTS_RTXVULKAN_SHADERS_LIB_BOUNCED_GLSL

// A solid's one bounce: its draw and its ray (`bounce.comp`), and what the bounce's stages write of what it
// brought back, the bounce's own where its ray met nothing and the landing's where it met a surface
// (`landing.comp`).


#include "shared/traceconstants.h"
#include "gbuffer.h"
#include "visibility.h"

#include "bindings.glsl"
#include "census.glsl"
#include "frame.glsl"
#include "gather.glsl"
#include "gloss.glsl"
#include "pixels.glsl"
#include "random.glsl"
#include "response.glsl"
#include "sky.glsl"
#include "stage.glsl"

/// What one bounce brings back, in the two halves `storeBounced` writes apart.
struct Bounce
{
    /// Per unit albedo, as the direct light's diffuse half is: the composite multiplies it by the
    /// diffuse albedo.
    vec3 mDiffuse;

    /// The share of `mDiffuse` that is the fill, `Arriving::mFill`: the composite multiplies it by
    /// the ambient albedo in place of the diffuse one.
    vec3 mFill;

    /// Whole: what the lobe reflects toward the eye. **It stays out of the indirect channel, because
    /// it is not multiplied by the diffuse albedo** — a metal has none, and in the indirect term its
    /// whole reflection would be multiplied by nought.
    vec3 mSpecular;
};

/// Which way a bounce leaves, and what it is worth.
struct BounceDraw
{
    vec3 mTowards;

    /// What light arriving along `mTowards` is worth to the half that drew it, over the chance of
    /// every draw that chose it but the sheet's side. Nought where the lobe reflected below the
    /// shading normal's horizon.
    vec3 mWeight;

    /// Only the reflected ray sees a picture of the world. Both lobes of a glossy face can
    /// have coloured weights, even when the ray drawn is diffuse.
    uint mKind;

    /// How fast the ray's cone opens: `BOUNCE_SPREAD` for the diffuse half, and for the lobe the pixel's
    /// own spread widened by the lobe's width, `ggxConeWidth`, as the water widens its reflection by its
    /// slopes.
    float mSpread;
};

/// What arrives along a bounce, whole, and the part of it the surface that drew it reflects by its ambient
/// albedo.
///
/// **The rest is reflected by the diffuse albedo**: the lights at the far hit and its glow, which is lamp
/// light bounced off another surface.
struct Arriving
{
    vec3 mWhole;

    /// The rasterizer's ambient term: the sky the ray escaped to, which is the fill out of doors, or
    /// the far hit's `pathEnd`, which is the fill a path ends at.
    vec3 mFill;
};

/// What a bounce brings back when it reaches nothing: the fill, whole.
///
/// **A room has nothing outside it, so a ray that got out of one brings back nothing.** The dome a room draws
/// is its fog colour standing in for the *picture* wherever a ray leaves the shell, and it is far brighter
/// than the room itself: lighting with it would draw a bright band along the foot of every wall.
/// `mAmbientFromSky` is where a cell answers whether its sky is a light, and `ambientRayOf` reads the same
/// field.
///
/// **The lobe's escape finds the sky a mirror shows**, `reflectedSky`: a reflection is a picture of the world,
/// the deck, the sheets and the stars where they are, and no fill.
vec3 bounceEscape(vec3 position, BounceDraw drawn, vec3 weight)
{
    if (!skyLights())
        return vec3(0.0);

    const vec3 sky = drawn.mKind == LANDING_SPECULAR
        ? reflectedSky(position, drawn.mTowards, 0.5 * drawn.mSpread, false)
        : skyGlow(drawn.mTowards);
    const vec3 daylight = daylightReaching(position);
    return weight * sky * daylight;
}

/// What arrives along a bounce that reached nothing, `escaped` (`bounceEscape`): the fill, whole.
Arriving escapedArriving(vec3 escaped)
{
    return Arriving(escaped, escaped);
}

/// Which way the eye's bounce leaves a surface, and what the light that arrives along it is worth.
///
/// **A Lambert surface draws the cosine about the face `sampledFace` chose**, worth one.
///
/// **A glossy surface draws which half, in proportion to what each sends toward the eye**: the lobe at the
/// chance `lum(Es) / (lum(Es) + lum(c_diff))`, its specular albedo against its diffuse one, and each half's
/// sample divided by its own chance, which keeps the sum unbiased.
///
/// **The lobe's sample under the map's occlusion** (`occludedLobe`), since what it brings back is indirect light,
/// which the relief no ray meets shuts as it shuts the diffuse half's. The chance stays the open lobe's, so an
/// occluded surface draws the paths an open one draws.
///
/// **Both directions are drawn and the chance selects one.** Which half is a coin per lane, so a branch on
/// it would run both halves in nearly every warp; the select runs each once and jumps nowhere.
///
/// **Off the near face only**: the lobe reflects and the far face of a sheet transmits, so `GatherRun` gives a
/// light behind a sheet no lobe, and so does this.
///
/// **One pair for either half**, `STREAM_BOUNCE`'s: only one half is kept, so its spread across the screen
/// serves whichever it is.
///
/// @param cone the eye's cone at the stage that found the surface — the arms' camera for the
///        player's own arms — whose spread a reflection widens by.
/// @param ray which of the frame's bounce rays this is (`unitPairOfRay`), and `lobeSeed` the sequence
///        its choice of half is drawn from (`BounceSeeds::mLobe`).
BounceDraw bounceDraw(Surface surface, Gloss gloss, float face, uvec2 pixel, Cone cone, uint ray, uint lobeSeed)
{
    const vec2 draw = unitPairOfRay(pixel, STREAM_BOUNCE, ray);
    const vec3 scattered = cosineDirection(surface.mNormal * face, draw);

    BounceDraw drawn;
    drawn.mTowards = scattered;
    drawn.mWeight = vec3(1.0);
    drawn.mKind = surface.mTransmission > 0.0 ? LANDING_SHEET : LANDING_DIFFUSE;
    drawn.mSpread = BOUNCE_SPREAD;

    if (!gloss.mGlossy || face < 0.0)
        return drawn;

    // A metal's diffuse albedo is nought and its chance one, which the draw always takes; the
    // diffuse weight it divides by nought is never the one selected.
    const float reflected = dot(gloss.mAlbedo, LUMINANCE_WEIGHTS);
    const float chance = reflected / (reflected + dot(surface.mAlbedo, LUMINANCE_WEIGHTS));

    uint lobe = randomSeed(pixelKey(pixel) + lobeSeed);
    const bool specular = randomNext(lobe) < chance;

    const LobeSample sampled = lobeSample(gloss, draw);
    const vec3 diffuseWeight = (1.0 - fresnelAt(gloss, normalize(gloss.mToEye + scattered))) / (1.0 - chance);
    const float lobeSpread
        = min(cone.mSpread + ggxConeWidth(gloss.mAlpha, BOUNCE_SPREAD), BOUNCE_SPREAD);

    drawn.mTowards = specular ? sampled.mTowards : scattered;
    drawn.mWeight = specular ? sampled.mWeight * occludedLobe(surface, gloss) / chance : diffuseWeight;
    drawn.mKind = specular ? LANDING_SPECULAR : LANDING_WEIGHTED_DIFFUSE;
    drawn.mSpread = specular ? lobeSpread : BOUNCE_SPREAD;

    return drawn;
}

/// What a solid's one bounce brings back, off the half `bounceDraw` chose, in the pieces the channels keep:
/// the bounce's stage's draw and ray (`bounce.comp`), off the surface the eye's ray or a shore's bed ray
/// found.
///
/// **One bounce, traced only from the hit the eye found**: a walk with no recursion cannot bounce a bounce,
/// and the second hit gathers `pathEnd`, the flat ambient that stands in for the rest of the path.
///
/// **Two stages, the bounce and its landing** (`bounce.comp`, `landing.comp`): the draw and the ray here, whose
/// landing the landing's stage resolves and visits (`landingLightOf`).
struct BounceRun
{
    /// What the solid's lobe is divided by, as `specularModulation` packs it (`lobeModulationWord`), which
    /// the lobe's half of the bounce leaves the walk divided by, as the lamps' half is
    /// (`SeenSolid::mSpecular`).
    uint mModulationWord;

    /// The bounce: its draw, what light along it is worth, where it left from, its ray where one is
    /// traced, and the escape where the answer is known without one (`bounceEscape`).
    BounceDraw mDrawn;
    vec3 mWeight;
    vec3 mPosition;
    bool mBounceTraced;
    RayAsk mBounceRay;
    vec3 mEscaped;
};

BounceRun bounceRunOf()
{
    BounceRun run;
    // One where no solid stands, which the landing's stage divides nothing by.
    run.mModulationWord = packRgb9e5(vec3(1.0));
    run.mDrawn = BounceDraw(vec3(0.0, 0.0, 1.0), vec3(0.0), LANDING_DIFFUSE, BOUNCE_SPREAD);
    run.mWeight = vec3(0.0);
    run.mPosition = vec3(0.0);
    run.mBounceTraced = false;
    run.mBounceRay = noRay();
    run.mEscaped = vec3(0.0);
    return run;
}

/// What light along a bounce is worth to its pixel: the draw's own weight, the faces it answers for
/// (`faceWeight`), and its ray's share of the frame's.
vec3 bounceWorth(vec3 drawn, float faces)
{
    return drawn * faces * frame.mBounceShare;
}

/// What a traced bounce of `kind` is worth and divided by, read back past its traversal: stored where the draw
/// weighed itself (`storeBounce`), and otherwise the kind's own, whose draw is worth one.
StoredBounce bounceHandedAt(ivec2 stored, uint kind)
{
    const float faces = faceWeight(kind == LANDING_SHEET ? SHEET_TRANSMISSION : 0.0);
    return usesBounceWeight(kind) ? storedBounceAt(stored) : StoredBounce(bounceWorth(vec3(1.0), faces), vec3(1.0));
}

/// The bounce's draw off `surface`, and its ray where one is traced: the escape where the answer is known
/// without one.
///
/// @param cone the eye's cone at the stage that found the surface — the arms' camera for the
///        player's own arms — whose spread a reflection widens by.
/// @param ray which of the frame's `VisibilityConstants::mBounceRays` this is, counting the first as
///        nought. **Each is worth its share of the pixel's bounce**, one over their count, so the
///        rays a frame traces average into the one bounce's channels (`storeBounced`).
void startBounce(inout BounceRun run, Surface surface, Cone cone, uvec2 pixel, uint ray)
{
    const BounceSeeds seeds = bounceSeedsAt(ray);

    // **The specular half the solid's own gather made**, which is the surface's alone (`glossOf`),
    // so it is made again here where no gather runs.
    const Gloss gloss = glossOf(surface);
    run.mModulationWord = lobeModulationWord(gloss);

    // A sheet bounces off either face, and `SEED_SHEET_SIDE` says why the side is not drawn from the pair
    // the direction is.
    uint sideState = randomSeed(pixelKey(pixel) + seeds.mSide);
    float sided;
    const float face = sampledFace(surface.mTransmission, randomNext(sideState), sided);

    const BounceDraw drawn = bounceDraw(surface, gloss, face, pixel, cone, ray, seeds.mLobe);
    run.mDrawn = drawn;
    run.mPosition = surface.mPosition;

    // A reflection below the shading normal's horizon brings nothing back, and is not traced to
    // find that out.
    if (behindTheFace(drawn.mTowards, surface.mGeometric, face) || !(brightest(drawn.mWeight) > 0.0))
        return;

    const vec3 weight = bounceWorth(drawn.mWeight, sided);

    // **Far ground out of doors is handed the escape rather than asked whether it escaped**, which
    // is the same answer the miss below arrives at by tracing for it. `BOUNCE_REACH` says what that
    // costs and why the room is not in it.
    const vec3 fromEye = surface.mPosition - frame.mOrigin;
    if (skyLights() && surface.mGround && dot(fromEye, fromEye) > BOUNCE_REACH * BOUNCE_REACH)
    {
        run.mEscaped = bounceEscape(surface.mPosition, drawn, weight);
        return;
    }

    run.mWeight = weight;

    // **A ray query, and not a `traceRayEXT` the hardware could sort.** Sorting this one ray (Shader Execution
    // Reordering) was measured 20 percent slower out of doors and 30 in a room: a bounce indoors is short and
    // lands on the same few surfaces, so there is no coherence left to recover. A diffuse bounce is not drawn:
    // it carries light, and a surface it met from behind still carries it.
    run.mBounceTraced = true;
    run.mBounceRay
        = traceAsk(WorldRay(leaveSurface(surface.mPosition, stepOf(surface), drawn.mTowards), drawn.mTowards), 0.0,
            Cone(surface.mFootprint, drawn.mSpread), solidMask(frame.mRayMask), drawn.mKind == LANDING_SPECULAR);
}

/// What arrived, in the halves the channels keep. **The lobe takes the whole of it**: a reflection
/// is a picture of the world, and nothing in the rasterizer's sum reflects one by the ambient colour.
Bounce bounceOf(Arriving arriving, bool lobe)
{
    return lobe ? Bounce(vec3(0.0), vec3(0.0), arriving.mWhole) : Bounce(arriving.mWhole, arriving.mFill, vec3(0.0));
}

/// Only specular draws add to the lobe the direct pass has already written.
void storeBounced(uvec2 pixel, uint kind, Arriving arriving, vec3 modulation, uint ray)
{
    const uint width = frame.mEyes.mWorld.mWidth;
    const uint swap = fieldSwapOf(frame.mFrame);
    const ivec2 at = ivec2(pixel);

    // **What the path took off the way to the solid**, as the direct stage took it off the lamps'
    // half: the bounce carries it, and the albedo carries only the surface. The layers' share as
    // well, since the layers' stage lays nothing over the bounce.
    const vec4 through = imageLoad(stageThroughput, storedAt(at, width, swap));
    const vec3 transmittance = through.rgb * through.a;
    const Bounce bounced = bounceOf(arriving, kind == LANDING_SPECULAR);
    const ivec2 indirectAt = channelAt(CHANNEL_INDIRECT, at, width, swap);
    const ivec2 fillAt = channelAt(CHANNEL_FILL, at, width, swap);
    // **Written whole where nothing came before**, and not added to a nought: a negative zero plus
    // nought is a positive one, and the eye's bounce writes the bits it always wrote.
    const bool onto = ray != 0u;
    const vec3 indirectLight = onto ? imageLoad(indirect, indirectAt).rgb + bounced.mDiffuse * transmittance
                                    : bounced.mDiffuse * transmittance;
    const vec3 filled = onto ? imageLoad(fill, fillAt).rgb + bounced.mFill * transmittance
                             : bounced.mFill * transmittance;
    RTX_STORE_COUNTED(indirect, indirectAt, vec4(indirectLight, 1.0))
    RTX_STORE_COUNTED(fill, fillAt, vec4(filled, 1.0))

    // Avoid a read and a write for every diffuse sample on mapped tiles
    // (.notes/research/2026-12-29-stage-traffic.md).
    if (HAS_MAPS && kind == LANDING_SPECULAR)
    {
        const vec3 lobe = bounced.mSpecular / modulation * transmittance;
        const ivec2 specularAt = channelAt(CHANNEL_SPECULAR, at, width, swap);
        const vec4 lobeSoFar = imageLoad(specular, specularAt);
        RTX_STORE_COUNTED(specular, specularAt, vec4(lobeSoFar.rgb + lobe, lobeSoFar.a))
    }
}

#endif
