#ifndef OPENMW_COMPONENTS_RTXVULKAN_SHADERS_LIB_SHADING_GLSL
#define OPENMW_COMPONENTS_RTXVULKAN_SHADERS_LIB_SHADING_GLSL

// What an ordinary lit surface does with light: the direct sources it can ask about, the
// one bounce it traces for everything else, and the terms the filter demodulates by.

#include "brdf.h"
#include "camera.h"
#include "colour.h"
#include "look.h"
#include "scene.h"
#include "bindings.glsl"
#include "census.glsl"
#include "frame.glsl"
#include "gloss.glsl"
#include "lights.glsl"
#include "random.glsl"
#include "records.glsl"
#include "shadowed.glsl"
#include "sharedexponent.glsl"
#include "sky.glsl"
#include "traversal.glsl"
#include "underwater.glsl"

/// Which end of a path a surface is being shaded at.
///
/// **Not a count of bounces.** What separates them is whether the result is looked at: a seabed through water
/// and a face in a mirror are each what the pixel shows, so they are lit like anything else the eye can see,
/// and so is what a glossy lobe reflects. Only the diffuse hemisphere's far hit is a term nothing resolves on
/// its own, and only there is a light worth dropping.
const uint PATH_SEEN = 0u;
const uint PATH_INDIRECT = 1u;

/// A penumbra in the surface's own footprints, `footprint` world units each, from its radius in
/// world units: `SHADOW_PENUMBRA_DRAWN` where the bit was drawn, and `SHADOW_PENUMBRA_CLEAR` where no
/// ray was stopped.
float penumbraIn(bool drawn, float radius, float footprint)
{
    return drawn ? SHADOW_PENUMBRA_DRAWN
        : radius < SHADOW_PENUMBRA_CLEAR ? min(radius / max(footprint, 1e-6), SHADOW_PENUMBRA_CLEAR)
                                         : SHADOW_PENUMBRA_CLEAR;
}

/// Whether a shadow bit whose source carries `carried` of its field's `total` is drawn among sources: one
/// that carries less than all but `mShadowFloor` of the field's light is noise however hard its shadow, and
/// `penumbraIn` gives it the whole reach.
///
/// **Asked before its ray as well as after**, because a drawn bit's penumbra is the same whatever stopped
/// the ray: its ray needs no nearest occluder, and stops at the first (`passageAsk`).
bool drawnAmong(float carried, float total)
{
    return carried < (1.0 - frame.mShadowFloor) * total;
}

/// What a penumbra measured square to its light is on a receiver whose plane the light meets at `cosine`
/// (`planeCosine`): `1 / cosine` longer along the light's azimuth, held to `SHADOW_PENUMBRA_STRETCH`.
float receiverStretch(float cosine)
{
    return 1.0 / max(cosine, 1.0 / SHADOW_PENUMBRA_STRETCH);
}

/// `weight` where it is at least `minor`, and nought where it is under it: what a source draws by
/// where a source under the floor is never drawn (`VisibilityConstants::mShadowFloor`).
float drawable(float weight, float minor)
{
    return weight >= minor ? weight : 0.0;
}

/// One where a source has a weight and it is under the floor, and nought otherwise: the minor
/// sources whose light rides the drawn one's ray whole.
float minorWeight(float weight, float minor)
{
    return weight > 0.0 && weight < minor ? 1.0 : 0.0;
}

/// What one sky source delivers to a surface with nothing in the way: the diffuse half per unit
/// albedo, the share of that the lobe takes, and what the lobe reflects, all through the water over
/// the point.
struct SkyTerm
{
    vec3 mDiffuse;
    vec3 mTaken;
    vec3 mSpecular;
};

/// `choice`'s term, and nought where it weighs nothing: in daylight both moons, which then cost no
/// water column.
SkyTerm skyTermOf(SkyChoice choice, vec3 position, float footprint, Gloss gloss)
{
    if (!(choice.mLight.mWeight > 0.0))
        return SkyTerm(vec3(0.0), vec3(0.0), vec3(0.0));

    const vec3 water = lightThroughWater(
        bentPathAt(position, sunUnderWater(choice.mSky.mDirection)), footprint,
        waterCrossingOf(choice.mSky.mDirection).mInto);
    const vec3 diffuse = choice.mSky.mIrradiance * water * (choice.mCosine * INV_PI);
    return SkyTerm(diffuse, gloss.mGlossy ? diffuse * choice.mLight.mFresnel : vec3(0.0),
        gloss.mGlossy ? water * choice.mLight.mSpecular : vec3(0.0));
}

/// `term` times `scale`.
SkyTerm scaledTerm(SkyTerm term, float scale)
{
    return SkyTerm(term.mDiffuse * scale, term.mTaken * scale, term.mSpecular * scale);
}

/// `first` and `scale` of `second`.
SkyTerm joinedTerms(SkyTerm first, SkyTerm second, float scale)
{
    return SkyTerm(first.mDiffuse + second.mDiffuse * scale, first.mTaken + second.mTaken * scale,
        first.mSpecular + second.mSpecular * scale);
}

/// The rays a gather waits on, **in as few numbers as asking each at its turn takes**: where they leave from, the
/// sky's drawn source by its id and how its passage is asked. A stage asks each ray at its turn of them
/// (`skyLegAsk`, `lampRowAsk`) and holds no ask through the traversals before it: the sky's two legs held whole
/// were sixteen numbers a lane, where a stage's registers peak under a sky
/// (`docs/research/2026-11-15-radv-wave-tiers.md`).
struct GatherRays
{
    /// The shaded point, its lift (`Surface::mLift`) and the step off the triangle it stands on (`stepOf`), which a
    /// ray toward each source leaves from (`gatherLeaving`). **The lift whole and not a point a source**: the sky's and
    /// each held lamp's lifted point held through a stage's traversals took `direct` a tier of registers up on AMD's
    /// drivers (`docs/research/2026-11-24-direct-registers.md`).
    vec3 mAt;
    vec3 mLift;
    vec3 mStep;

    /// The sky's drawn source (`skySourceAt`), the sun where none was drawn; whether its passage is asked at all;
    /// and whether its occluder must be the nearest (`passageAsk`).
    uint mSkyPicked;
    bool mSkyAsked;
    bool mSkyNearest;

    /// The sequence the gather's hashed draws come from (`hashedGatherDraws`), for an asker that takes them and not
    /// the tile's.
    uint mSequence;
};

/// Where a ray of `rays` toward `towards`, of any length, leaves from: the shaded point lifted toward it
/// (`liftedToward`).
vec3 gatherLeaving(GatherRays rays, vec3 towards)
{
    return liftedToward(rays.mAt, rays.mLift, rays.mStep, towards);
}

/// Where the sky's rays of `rays` leave from: lifted toward its drawn source.
vec3 skyLeaving(GatherRays rays)
{
    return gatherLeaving(rays, skySourceAt(rays.mSkyPicked).mDirection);
}

/// Where the ray of `rays` toward the lamp at `row` of the light table leaves from: lifted toward the lamp.
vec3 lampLeaving(GatherRays rays, uint row)
{
    return gatherLeaving(rays, lightAt(row).mPosition - rays.mAt);
}

/// The *direct* light arriving at a point and turning back out of it: per unit albedo for the diffuse half,
/// and whole for the specular.
///
/// **Sources that can be asked where they are, and nothing else**: the sun and the lamps are each a known
/// direction and a shadow ray; what arrives by having bounced off something is the bounce's (`BounceRun`),
/// and a fill here would count that half twice.
///
/// **The lobe is taken at the light the diffuse half drew, toward that light's centre**, and its estimate
/// divides by the same chances the diffuse one does.
///
/// **Everything but the rays' answers**, worked out before either ray (`startGather`): the sky's passage
/// (`skyLegAsk`) and the held lamp's ray (`lampRowAsk`) are the caller's to trace and to finish the light with
/// (`pathEndLightOf`, `solidLightOf`).
struct GatherRun
{
    /// The pixel's own key, `pixelKey`, which every sequence here is drawn from with a `SEED_`
    /// added: `mLamps`, and `SEED_INDIRECT_LIGHT` for the bounce's rate.
    uint mKey;

    /// Which draw sequence the lamp reservoir steps. **One per depth of the path**, because a bounce
    /// shades a second surface and two reservoirs stepping one sequence would keep correlated lamps
    /// at both ends of it.
    uint mLamps;

    /// `PATH_SEEN` or `PATH_INDIRECT`. It decides whether the moons are asked at all, and whether
    /// the rest of this is drawn at `INDIRECT_LIGHT_RATE` or spent on every hit.
    uint mPath;

    /// Whether the sky's source and the lamps' diffuse half are handed back apart, `mSkyDiffuse` and the
    /// reservoir's unshadowed sum and what is beside each, for the shadow denoiser (`CHANNEL_SHADOWED`,
    /// `CHANNEL_LAMPED`): the solid a pixel shows splits — the eye's own, or what a water path found — and
    /// the pane and the bounce compose.
    bool mSplit;

    /// Whether the shadow rays' draws come from the tile at the pixel (`STREAM_SUN_DISC`): the eye's
    /// own split hit's.
    bool mBlue;

    /// The sky's sources as the start weighed them: unsplit, their estimate under the one ray; split, every
    /// source's light as though the ray got through — the diffuse half per unit albedo and net of the
    /// lobe's share, and the lobe whole — and how far a penumbra on this surface stretches toward the drawn
    /// source (`GatherRays::mSkyPicked`).
    SkyTerm mSkyEstimate;
    vec3 mSkyDiffuse;
    vec3 mSkySpecular;
    float mSkyStretch;
    float mSkyCarried;
    float mSkyWeight;

    /// The lamp the reservoir held, what the darkening lamps take off, and how far a penumbra on this
    /// surface stretches toward the held lamp. **Split, the lamps off the tile's list alone**, and the
    /// same of the lamps on it beside: `weighLampStrata`. Unsplit, every lamp, and the listed reservoir
    /// weighs nothing.
    Reservoir mKept;
    vec3 mDarkening;
    float mLampStretch;
    Reservoir mListed;
    float mListedStretch;
    float mFootprint;

    /// What its rays are asked of.
    GatherRays mRays;
};

GatherRun gatherRunOf(uint key, uint lamps, uint path, bool split, bool blue)
{
    GatherRun run;
    run.mKey = key;
    run.mLamps = lamps;
    run.mPath = path;
    run.mSplit = split;
    run.mBlue = blue;
    run.mSkyEstimate = SkyTerm(vec3(0.0), vec3(0.0), vec3(0.0));
    run.mSkyDiffuse = vec3(0.0);
    run.mSkySpecular = vec3(0.0);
    run.mSkyStretch = 1.0;
    run.mSkyCarried = 0.0;
    run.mSkyWeight = 0.0;
    run.mKept = noLamps();
    run.mDarkening = vec3(0.0);
    run.mLampStretch = 1.0;
    run.mListed = noLamps();
    run.mListedStretch = 1.0;
    run.mFootprint = 0.0;
    run.mRays = GatherRays(vec3(0.0), vec3(0.0), vec3(0.0), SKY_SOURCE_SUN, false, false, 0u);
    return run;
}

/// The draws a gather's rays take on their sources: a pair on the sky's disc, the number its source is picked
/// by, and a pair on the held lamp's.
struct GatherDraws
{
    vec2 mSun;
    float mSkyPick;
    vec2 mLamp;
};

/// The draws of the gather whose hashed sequence stands at `state`, which they step: **the same five numbers
/// whoever asks**, the gather's start and a stage that asks a ray at its turn (`GatherRays::mSequence`).
///
/// **Where on a source a shadow ray leaves from is drawn before anything is weighed**, so it does not depend on
/// how many lamps the cell held: the two pairs sit at a fixed place in the sequence and the reservoir's own
/// draws follow them.
GatherDraws hashedGatherDraws(inout uint state)
{
    const vec2 sun = vec2(randomNext(state), randomNext(state));
    const float skyPick = randomNext(state);
    const vec2 lamp = vec2(randomNext(state), randomNext(state));
    return GatherDraws(sun, skyPick, lamp);
}

/// How far a penumbra on a surface facing `facing` at `position` stretches toward the lamp `kept` held, or one
/// where it held none.
float heldLampStretch(Reservoir kept, Facing facing, vec3 position)
{
    return kept.mWeight > 0.0
        ? receiverStretch(planeCosine(facing, normalize(lightAt(kept.mLamp).mPosition - position)))
        : 1.0;
}

/// What the start of a gather works out of `surface` and asks of its sky: everything but the rays' answers.
///
/// @param list the lamps the tile saw last frame, which a split gather draws its listed lamp from: none for an
///        unsplit one, and none where the tile has no list.
void startGather(inout GatherRun run, Surface surface, Gloss gloss, uvec2 pixel, LampList list)
{
    const bool split = run.mSplit;
    const vec3 position = surface.mPosition;
    const Facing facing = facingOf(surface);

    // Only the shadow rays leave from the surface the normals describe (`Surface::mLift`), lifted toward each
    // source by how near it stands to the facet's terminator (`liftedToward`): what a light delivers is weighed
    // at the point shaded, the one the eye sees.
    run.mRays.mAt = position;
    run.mRays.mLift = surface.mLift;
    run.mRays.mStep = stepOf(surface);
    run.mRays.mSequence = run.mKey + run.mLamps;

    // **The eye's own split hit takes its draws from the tile**, the pick here (`STREAM_SKY_PICK`) and its rays'
    // at their turns (`direct.comp`), and the sequence steps past the hashed ones all the same, so the
    // reservoir's draws stay where they were.
    uint state = randomSeed(run.mRays.mSequence);
    const float skyHashed = hashedGatherDraws(state).mSkyPick;
    const float skyPick = run.mBlue ? randomAt(pixel, STREAM_SKY_PICK) : skyHashed;

    // **The lamps before the sky**, whose walk draws no number the sky's choice reads: the sky's terms and its
    // passage are then made after the walk and not held through it.
    //
    // A lamp loses nothing to the water, where the sun and the sky both lose the column above the point: it is
    // usually standing in the same water as what it lights, and the depth over the two of them is not between
    // them.
    //
    // **With one lamp in the cell the sum is that lamp's weight** and the ratio is one.
    //
    // **The lobe takes the held lamp's own lobe, kept from the weighing**, and the reservoir's share: the
    // estimate of the lobe over every lamp is then the one the diffuse half makes, with the lobe where the
    // cosine was.
    Reservoir kept = noLamps();
    Reservoir listed = noLamps();
    // **Every lamp at a split hit, a stratum each, whose unshadowed sums must be exact, and a fixed count of
    // candidates everywhere else** (`VisibilityConstants::mLampCandidates`): a path's far end and a pane cost what
    // a lamp-dense cell costs only where it is seen.
    if (split)
        weighLampStrata(listed, kept, state, position, facing, INV_PI, gloss, surface.mLampLit, list);
    else
        weighLamps(kept, state, position, facing, INV_PI, gloss, surface.mLampLit, frame.mLampCandidates);
    // The held lamp's point where a path end's ray leaves from (`pathEndLightOf`), made here and not there: made
    // past the sky's terms, it took NVIDIA's landing from 384 bytes of shared memory to 1152. A stage's strata lift
    // theirs at their turns (`heldLampRay`). Its row read only where one was held: a picture no lamp lights may
    // have no row.
    kept.mFrom = position;
    if (kept.mWeight > 0.0)
        kept.mFrom = lampLeaving(run.mRays, kept.mLamp);
    run.mKept = kept;
    run.mListed = listed;

    // **The lamps that take light away take it off the lamps' exact sum and no further**, floored at nought
    // as the rasterizer clamps its lighting: the sun, the sky and the bounce stay whole.
    run.mDarkening = darkeningAt(
        position, facing, INV_PI, surface.mLampLit && (kept.mWeight > 0.0 || listed.mWeight > 0.0));
    run.mLampStretch = split ? heldLampStretch(kept, facing, position) : 1.0;
    run.mListedStretch = heldLampStretch(listed, facing, position);

    // **The sky's sources are weighed and drawn the way the lamps are.** What each would deliver unshadowed is
    // its weight (its cosine and irradiance, all that can be known without tracing); one is drawn in
    // proportion, one ray goes to it, and its share is divided by the draw. By day the moons weigh nothing and
    // by night the sun weighs nothing, so only the hour either side of dusk spends one ray on two sources, and
    // the accumulator carries the noise that buys.
    //
    // **The disc is sampled for visibility and not for radiometry**, the sharper of the two estimators and not
    // a saving.
    //
    // **The moons are asked only where the eye can see the surface**: a bounce's far hit is an indirect term
    // nothing resolves on its own, so a moon's shadow ray there was the dimmest half of the dimmest thing in
    // the frame.
    //
    // **The pick is `pickByWeight`'s**, which says why it is made against the weights.
    const bool lunar = moonsUp() && run.mPath == PATH_SEEN;
    const SkyChoice sun = skyChoiceAt(SKY_SOURCE_SUN, facing, sunUp(), gloss);
    const SkyChoice masser = skyChoiceAt(SKY_SOURCE_MASSER, facing, lunar, gloss);
    const SkyChoice secunda = skyChoiceAt(SKY_SOURCE_SECUNDA, facing, lunar, gloss);

    // **A source under `mShadowFloor` of the sky's weight is never the one drawn** (decision 3): its light
    // is in the sum below, and it takes the drawn source's ray.
    const float skyWeight = sun.mLight.mWeight + masser.mLight.mWeight + secunda.mLight.mWeight;
    const float minor = frame.mShadowFloor * skyWeight;
    const WeightedPick pick = pickByWeight(drawable(sun.mLight.mWeight, minor), drawable(masser.mLight.mWeight, minor),
        drawable(secunda.mLight.mWeight, minor), skyPick);

    // What the bit's source carries of the sky's light, as the pair `skyCarried / skyWeight`: its
    // weight over every source's, the minor ones counted against it.
    run.mSkyCarried = 0.0;
    run.mSkyWeight = skyWeight;
    if (pick.mTotal > 0.0)
    {
        const SkyChoice picked = pick.mIndex == 0u ? sun : (pick.mIndex == 1u ? masser : secunda);
        run.mSkyCarried = picked.mLight.mWeight;

        // Split, the rays' own bit is handed back and the rest of the estimate is made as though they got
        // through: the product of the two is the estimate unsplit, and the bit is what a denoiser filters
        // in its place.
        //
        // The pick's index is the source's id: `pickByWeight` was handed the three in their ids' order.
        run.mRays.mSkyPicked = pick.mIndex;
        run.mRays.mSkyAsked = true;
        run.mRays.mSkyNearest = split && !drawnAmong(picked.mLight.mWeight, skyWeight);

        // **Each source's term whole, as the lamps' unshadowed sum is**: split, every source with a weight
        // is in the light the bit multiplies, so a pixel's hue is the sources' and not the pick's; unsplit,
        // the drawn one over its chance and the minor ones whole, under the one ray.
        const SkyTerm sunTerm = skyTermOf(sun, position, surface.mFootprint, gloss);
        const SkyTerm masserTerm = skyTermOf(masser, position, surface.mFootprint, gloss);
        const SkyTerm secundaTerm = skyTermOf(secunda, position, surface.mFootprint, gloss);
        const SkyTerm pickedTerm = pick.mIndex == 0u ? sunTerm : (pick.mIndex == 1u ? masserTerm : secundaTerm);

        if (split)
        {
            const SkyTerm every = joinedTerms(joinedTerms(sunTerm, masserTerm, 1.0), secundaTerm, 1.0);
            run.mSkyDiffuse = every.mDiffuse - every.mTaken;
            run.mSkySpecular = every.mSpecular;
            run.mSkyStretch = receiverStretch(planeCosine(facing, picked.mSky.mDirection));
        }
        else
        {
            const SkyTerm minors = joinedTerms(
                joinedTerms(scaledTerm(sunTerm, minorWeight(sun.mLight.mWeight, minor)), masserTerm,
                    minorWeight(masser.mLight.mWeight, minor)),
                secundaTerm, minorWeight(secunda.mLight.mWeight, minor));
            run.mSkyEstimate = joinedTerms(minors, pickedTerm, pick.mWhole ? 1.0 : 1.0 / pick.mChance);
        }
    }

    run.mFootprint = surface.mFootprint;
}

/// The sky's path to `from`, where its rays leave, bent at the water (`bentPathAt`).
BentPath skyBentPath(GatherRays rays, vec3 from)
{
    return bentPathAt(from, sunUnderWater(skySourceAt(rays.mSkyPicked).mDirection));
}

/// A leg of the sky's passage of `rays` from `from`, asked at its turn: the first, or the one over the water
/// (`over`), as `SkyPassageRun` asks them. None where the gather asked no sky.
///
/// @param from where the sky's rays leave: `skyLeaving`, or the one start a path end's rays share
///        (`PathEndRays::mLeaving`).
/// @param draw the gather's pair on the sky's disc (`GatherDraws::mSun`).
RayAsk skyLegAsk(GatherRays rays, vec3 from, vec2 draw, bool over)
{
    if (!rays.mSkyAsked)
        return noRay();

    const SkyPassageRun passage = skyPassageRunOf(
        skySourceAt(rays.mSkyPicked), from, rays.mStep, skyBentPath(rays, from), draw, rays.mSkyNearest);
    return over ? skyPassageOverAsk(passage) : skyPassageFirstAsk(passage);
}

/// The sky's passage of `rays` from `from` once its legs answered `first` and `over`: joined where it is bent at
/// the water (`joinedPassage`), and the one leg's where it is not.
Passage skyLegsJoined(GatherRays rays, vec3 from, Passage first, Passage over)
{
    const BentPath bent = skyBentPath(rays, from);
    return rays.mSkyAsked && bent.mDepth > 0.0
        ? joinedPassage(first, over, bent.mPath, skySourceAt(rays.mSkyPicked).mLimb)
        : first;
}

/// Whether a gather a path's far end makes, keyed `key` and drawn from the sequence `seed`
/// (`BounceSeeds::mIndirect`), is drawn to run where the sky lights (`INDIRECT_LIGHT_RATE`): asked by
/// the gather and by the stage that lists its landing (`appendLandings`).
bool indirectGatherDrawn(uint key, uint seed)
{
    uint rate = randomSeed(key + seed);
    return randomNext(rate) < INDIRECT_LIGHT_RATE;
}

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

/// `specularModulation`'s shared-exponent word, before it is unpacked: what a stage hands another
/// that divides by the same number (`BounceRun::mModulationWord`).
uint lobeModulationWord(Gloss gloss)
{
    return packRgb9e5(max(gloss.mAlbedo, vec3(SPECULAR_ALBEDO_FLOOR)));
}

/// What the lobe's light is divided by before the glossy filter averages it, and the composite multiplies
/// back: `gloss`'s split-sum specular albedo (`Gloss::mAlbedo`).
///
/// **Rounded to what the answer packs before anything is divided by it** (`packRgb9e5`, whose every value a
/// half holds as well), so the light divided by this and the channel the composite multiplies by are one
/// number.
vec3 specularModulation(Gloss gloss)
{
    return mix(vec3(1.0), unpackRgb9e5(lobeModulationWord(gloss)), bvec3(gloss.mGlossy));
}

/// What a surface is in the filter's and the composite's terms: its shading normal, its two
/// albedos, and what its lobe's light is multiplied by: `specularModulation`, or one where the lobe's
/// light is not taken apart.
SurfaceResponse responseOf(Surface surface, vec3 specular)
{
    // Counted here, because its code is a whole number whatever the normal was.
    countNotFinite(surface.mNormal);
    return SurfaceResponse(packSurfaceNormal(surface.mNormal), surface.mAlbedo, surface.mAmbientAlbedo, specular);
}

/// `albedo`, one of `surface`'s, as it reflects indirect light under the occlusion its specular map paints
/// (`indirectVisibility`). A surface with no such map keeps the albedo to the bit, and a program with no maps
/// compiles this out.
vec3 occludedAlbedo(Surface surface, vec3 albedo)
{
    if (!HAS_MAPS)
        return albedo;

    return albedo * indirectVisibility(surface.mOcclusion, albedo);
}

/// What the lobe of `surface`, `gloss`, reflects of the indirect light under the occlusion its specular map paints,
/// per channel: Lagarde's specular occlusion (`specularOcclusion`) through Jimenez's light bounced inside what the
/// map occludes at the lobe's own reflectance (`indirectVisibility`), as Unity's HDRP takes it
/// (`GTAOMultiBounce(specularOcclusion, fresnel0)`). One where there is no map.
vec3 occludedLobe(Surface surface, Gloss gloss)
{
    if (!HAS_MAPS)
        return vec3(1.0);

    return indirectVisibility(
        specularOcclusion(gloss.mToEyeCosine, surface.mOcclusion, gloss.mAlpha), surface.mSpecular);
}

/// What Night-Eye's lift adds to a surface, per unit of lift, in display values: its ambient albedo
/// encoded, as the rasterizer adds `texture × A × lift` to every fragment it lights — in the values
/// it displays, with nothing to occlude it and no exposure to adapt it away. `CHANNEL_LIFT`.
vec3 liftOf(Surface surface)
{
    return encodeSrgb(surface.mAmbientAlbedo);
}

/// What `surface` sends of its own along the ray that found it, whatever lights it: its glow, its emissive map's,
/// and its sheet. **One statement, at the scale its reader takes the original's one at.**
///
/// @param white,sheetWhite the radiance the original's one is worth in the glows and in the sheet: the eye's
///        (`shownWhite`) in both, and a bounce's (`landingLightOf`).
vec3 glowOf(Surface surface, float white, float sheetWhite)
{
    // The emissive colour joins the light rather than the albedo, which is where the original engine puts
    // it: it sums the term with the diffuse and ambient light and multiplies the whole by the texture
    // (`files/shaders/compatibility/objects.frag:232`).
    return (surface.mAlbedo * surface.mEmissiveColour + surface.mEmitted) * white + surface.mSheetAdded * sheetWhite;
}

/// What the eye sees `surface` send of its own (`glowOf`), at `SHOWN_WHITE`'s whatever the exposure.
vec3 seenGlowOf(Surface surface)
{
    const float white = shownWhite();
    return glowOf(surface, white, white);
}

/// What a surface sends back, with the shadowed sources kept apart: `CHANNEL_SHADOWED`'s and
/// `CHANNEL_LAMPED`'s records beside everything else.
struct SplitLight
{
    /// Everything but the shadowed sources.
    vec3 mRest;

    /// The sky's source and the lamps, each as though its rays got through, with what of it got through and its
    /// penumbra. `noShadowed` where nothing split them off.
    Shadowed mSky;
    Shadowed mLamps;
};

/// Which face of a surface a diffuse sample leaves by, and what the sample is then worth.
///
/// **A sheet has two hemispheres and one ray.** Its diffuse response is the near hemisphere whole and the far
/// one at `transmission`, so the far side is taken with probability `transmission / (1 + transmission)` and
/// either sample is weighed by `1 + transmission`: the two integrals' sum, in one ray. A solid never draws: its
/// weight is one and its near face is its own.
///
/// **A sign rather than an axis, because a face is two vectors**: the hemisphere is drawn about the shading
/// normal and bounded by the triangle's plane, and the far face is the far side of both, so the caller needs
/// the turn to apply to each.
///
/// @param draw one number in `[0, 1)`, read only where there is a far side to choose.
float sampledFace(float transmission, float draw, out float weight)
{
    weight = 1.0 + transmission;
    return transmission > 0.0 && draw * weight > 1.0 ? -1.0 : 1.0;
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

    /// Whether the answer is the ray's at all: nought, with no ray, behind the face or past the rate.
    bool mReaches;

    /// What the ray's answer is worth: the sheet's `sampledFace` weight, and over the rate out of
    /// doors.
    float mWeight;
    bool mRated;
};

/// @param normal the hemisphere's axis: a surface's shading normal, or nothing for a froxel of the air
///        (`weighLamps`' contract), which has no side to face away from, so what stands over it is asked over
///        the whole sphere.
/// @param plane the surface's own triangle, as `behindTheFace` takes it and as the ray leaves it
///        (`leaveSurface`): nought for a froxel, which starts where it is.
/// @param rounding how far `position` can stand off that triangle, `Surface::mRounding`.
AmbientRay ambientRayOf(vec3 position, vec3 normal, vec3 plane, float rounding, float transmission, uint seed)
{
    uint state = randomSeed(seed);
    const vec2 draw = vec2(randomNext(state), randomNext(state));

    AmbientRay ray = AmbientRay(noRay(), false, 1.0, false);
    vec3 towards;

    if (dot(normal, normal) > 0.0)
    {
        const float face = sampledFace(transmission, transmission > 0.0 ? randomNext(state) : 0.0, ray.mWeight);
        towards = cosineDirection(normal * face, draw);

        if (behindTheFace(towards, plane, face))
            return ray;
    }
    else
        towards = sphereDirection(draw);

    // **How far to look for the occluder is what a room changes first.** In a room the ambient is the `AMBI`
    // fill, which stands for the room's own bounces, so a wall is not an occluder of it but the thing making
    // it, and a ray run to the walls comes back blocked everywhere and darkens every interior. What does
    // occlude it stands between a point and the room: a pillow over a sheet, a chest against a wall.
    if (!skyLights())
    {
        ray.mReaches = true;
        ray.mRay = ambientAsk(leaveSurface(position, plane * rounding, towards), towards, ROOM_FILL_REACH);
        return ray;
    }

    // Drawn last, so a solid's direction and a sheet's side are the numbers they were.
    if (randomNext(state) >= AMBIENT_EXTERIOR_RATE)
        return ray;

    ray.mReaches = true;
    ray.mRated = true;
    ray.mRay = ambientAsk(leaveSurface(position, plane * rounding, towards), towards, frame.mReach);
    return ray;
}

/// How much of the ambient the point an `AmbientRay` left can see, from what its ray answered.
float ambientAnswered(AmbientRay ray, RayAnswer answered)
{
    if (!ray.mReaches)
        return 0.0;

    const float through = throughAnswered(answered);
    return ray.mRated ? ray.mWeight * through / AMBIENT_EXTERIOR_RATE : ray.mWeight * through;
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
    const float reaching = ambientRay.mReaches
        ? (ambientRay.mRated ? ambientRay.mWeight / AMBIENT_EXTERIOR_RATE : ambientRay.mWeight)
        : 0.0;
    light.mFill = occludedAlbedo(surface, surface.mAmbientAlbedo) * pathEnd(surface.mPosition, reaching);
    light.mRays.mAmbient = ambientRay.mRay;
}

/// The light at `surface`, a path's end, drawn for `pixel`, and no fill (`addOccludedFill`).
///
/// @param lamps the `SEED_` the lamp reservoir draws from with the pixel's key.
/// @param indirect the `SEED_` whether the gather runs is drawn from (`indirectGatherDrawn`).
/// @param path as `GatherRun` takes it.
PathEndLight pathEndLightOf(Surface surface, uvec2 pixel, uint lamps, uint indirect, uint path)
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
    GatherRun gather = gatherRunOf(key, lamps, path, false, false);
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
        const SkyTerm estimate = gather.mSkyEstimate;
        light.mSkyDiffuse = (estimate.mDiffuse - estimate.mTaken) * rated;
        light.mSkySpecular = estimate.mSpecular * rated;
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
        uint state = randomSeed(rays.mGather.mSequence);
        const GatherDraws draws = hashedGatherDraws(state);
        RayAsk ask;
        if (turn == 0u)
            ask = rays.mAmbient;
        else if (turn == 1u)
            ask = skyLegAsk(rays.mGather, rays.mLeaving, draws.mSun, false);
        else if (turn == 2u)
            ask = skyLegAsk(rays.mGather, rays.mLeaving, draws.mSun, true);
        else if (rays.mLamp != LAMP_LIST_NONE)
            ask = lampRowAsk(rays.mLamp, rays.mLeaving, rays.mGather.mStep, draws.mLamp, false);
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
    PathEndLight light = pathEndLightOf(surface, pixel, paneSeed(layer), SEED_INDIRECT_LIGHT, PATH_SEEN);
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

    /// Whether the lobe drew it. **A reflection is a picture of the world**, so its ray draws the
    /// faces the world shows, as the water's does, and its far hit is shaded as seen — `PATH_SEEN`
    /// says why.
    bool mSpecular;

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

    const vec3 sky = drawn.mSpecular ? reflectedSky(position, drawn.mTowards, 0.5 * drawn.mSpread, false)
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
    drawn.mSpecular = false;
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
    drawn.mSpecular = specular;
    drawn.mSpread = specular ? lobeSpread : BOUNCE_SPREAD;

    return drawn;
}

/// What a solid the eye found sends back, in the channels' pieces, but its bounce: `BounceRun`'s,
/// which `bounce.comp` traces.
struct SeenSolid
{
    /// Everything resolved but what a filter takes, the glow, in `mRest`, and what the sky's source
    /// and the lamps add and whether each one's ray got through: `CHANNEL_SHADOWED` and
    /// `CHANNEL_LAMPED`.
    SplitLight mLight;

    /// What the lobe reflects of the lamps, per unit of `SurfaceResponse::mSpecular`, and the perceptual
    /// roughness of the lobe that reflects it, or `SPECULAR_NO_LOBE`: `CHANNEL_SPECULAR`, to which the
    /// bounce adds its own.
    vec3 mSpecular;
    float mRoughness;
};

/// What a solid is in the filter's terms beside its light, and its lobe's roughness, out of the
/// surface and its gloss (`glossOf`) alone: what `solidLightOf` makes of it, and what the trace writes
/// of a solid whose light the direct stage gathers (`direct.comp`).
struct SolidLook
{
    SurfaceResponse mResponse;
    float mRoughness;
};

SolidLook solidLookOf(Surface surface, Gloss gloss)
{
    // **The two the composite multiplies the bounce and the fill back by, and so those alone**: the direct
    // stage lights the surface by `Surface::mAlbedo`. Past the filter, for the reason the albedo is: a crack
    // is detail the light behind it is not.
    SurfaceResponse response = responseOf(surface, specularModulation(gloss));
    response.mDiffuse = occludedAlbedo(surface, response.mDiffuse);
    response.mAmbient = occludedAlbedo(surface, response.mAmbient);
    return SolidLook(response, gloss.mGlossy ? surface.mRoughness : SPECULAR_NO_LOBE);
}

/// One stratum of the lamps as a solid the eye found takes it, before its ray is answered, **in as few numbers as a
/// ray's answer needs**, since they stand through every traversal of the direct stage: how much the stratum's lamps
/// add as though the held lamp's ray got through, as a luminance, which its ray is weighed by in the lamps'
/// fraction (`shadowedLamps`); the held lamp's lobe per unit of `specularModulation`, its share in; what the
/// penumbra is made of — the held lamp's radius stretched as a penumbra on this surface stretches toward it, and
/// whether its bit is drawn among its stratum's lamps (`drawnAmong`), its distance measured past the rays
/// (`heldLampDistance`); and the held lamp's row of the light table, `LAMP_LIST_NONE` where it held none, which the ray
/// is asked of at its turn (`heldLampRay`).
struct HeldLamps
{
    float mWeight;
    vec3 mLobe;
    float mStretchedRadius;
    bool mDrawn;
    uint mRow;
};

/// The stratum `kept` weighed on `surface` and its `gloss`: its unshadowed light less its share of what the
/// darkening lamps take off every lamp's (`darkening` of `unshadowed`, the strata's sum), and its held lamp's lobe,
/// each under the relief's own shadow toward the held lamp, the light into `light`.
HeldLamps heldLampsOf(Reservoir kept, float stretch, vec3 darkening, vec3 unshadowed, Surface surface, Gloss gloss,
    out vec3 light)
{
    HeldLamps lamps;

    // **The darkening off each stratum by its share of the exact sum**, as `pathEndLightOf` takes it off one
    // lamp's estimate: the strata's lights then sum to the sum less the darkening, floored at nought, and a
    // stratum that holds every lamp keeps its sum to the bit where nothing darkens.
    light = surface.mAlbedo * kept.mUnshadowed * (1.0 - min(darkening / max(unshadowed, vec3(1e-30)), vec3(1.0)));
    vec3 lobe = gloss.mGlossy ? kept.mSpecular * heldShare(kept) / specularModulation(gloss) : vec3(0.0);
    lamps.mDrawn = drawnAmong(kept.mWeight, kept.mTotal);
    lamps.mRow = kept.mWeight > 0.0 ? kept.mLamp : LAMP_LIST_NONE;

    // The held lamp's row, read only where one was held: a picture no lamp lights may have no row.
    lamps.mStretchedRadius = 0.0;
    if (kept.mWeight > 0.0)
    {
        const GpuLight lamp = lightAt(kept.mLamp);
        lamps.mStretchedRadius = lamp.mSourceRadius * stretch;

        // **The relief's own shadow on the stratum's light** (`reliefLit`), whole and not drawn into a bit, so
        // the shadow filter blurs no shadow the size of a texel: the held lamp's over every lamp of its stratum,
        // as the ratio estimator weighs their light by its ray.
        if (HAS_RELIEF && surface.mReliefSite.mMap != NO_TEXTURE)
        {
            const vec3 toLamp = lamp.mPosition - surface.mPosition;
            const float relief = reliefLit(surface.mReliefSite, normalize(toLamp),
                lamp.mSourceRadius / max(length(toLamp), lamp.mSourceRadius));
            light *= relief;
            lobe *= relief;
        }
    }
    lamps.mWeight = dot(light, LUMINANCE_WEIGHTS);
    lamps.mLobe = lobe;
    return lamps;
}

/// The shadow ray of a stratum's held lamp, leaving `rays`' point lifted toward the lamp (`lampLeaving`), aimed by
/// the eye's draw `draw` of the tile (`STREAM_LAMP_DISC`, `STREAM_LAMP_DISC_LISTED`): the nearest occluder's where its
/// lamp carried all of its stratum's light, which the penumbra is made of. None where it held no lamp.
RayAsk heldLampRay(HeldLamps lamps, GatherRays rays, vec2 draw)
{
    if (lamps.mRow == LAMP_LIST_NONE)
        return noRay();

    return lampRowAsk(lamps.mRow, lampLeaving(rays, lamps.mRow), rays.mStep, draw, !lamps.mDrawn);
}

/// How far the held lamp of a stratum that holds one stands from where its ray leaves (`heldLampRay`), which its
/// penumbra is made of. **Measured past the rays and not held through them**, as the ray's start is made at its
/// turn: the two strata's distances held through the traversals stood in `direct` with the rest
/// (`docs/research/2026-11-24-direct-registers.md`).
float heldLampDistance(HeldLamps lamps, GatherRays rays)
{
    return length(lightAt(lamps.mRow).mPosition - lampLeaving(rays, lamps.mRow));
}

/// A stratum's penumbra once its ray answered `passage`, in `footprint`s, as `seenSolidOf` counts each: the whole
/// reach where its bit was drawn among its lamps or its ray crossed a translucent surface, and clear where it
/// lights nothing.
float strataPenumbra(HeldLamps lamps, GatherRays rays, Passage passage, float footprint)
{
    const float radius = lamps.mRow != LAMP_LIST_NONE
        ? lampPenumbra(lamps.mStretchedRadius, heldLampDistance(lamps, rays), passage.mOccluder)
        : SHADOW_PENUMBRA_CLEAR;
    return lamps.mWeight > 0.0 ? penumbraIn(lamps.mDrawn || passage.mThrough < 1.0, radius, footprint)
                               : SHADOW_PENUMBRA_CLEAR;
}

/// The wider of two penumbrae, clear where both are: the reach the shadow denoiser takes for a field whose value
/// is made of both.
float widerPenumbra(float one, float other)
{
    return one >= SHADOW_PENUMBRA_CLEAR ? other : (other >= SHADOW_PENUMBRA_CLEAR ? one : max(one, other));
}

/// The lamps' `light` once each stratum's ray answered, and what of it got through, **one fraction**: each
/// stratum's ray's open half times what its translucent surfaces let through, by its stratum's share of the light.
/// The ratio estimator a stratum, summed, which is an estimate of the same share of the same light whatever the list
/// put in each stratum (`CHANNEL_LAMPED_SHARE`), and all of it where no lamp lights the surface.
Shadowed shadowedLamps(vec3 light, HeldLamps rest, Passage restPassage, HeldLamps listed, Passage listedPassage,
    GatherRays rays, float footprint)
{
    const float whole = rest.mWeight + listed.mWeight;
    const float seen = rest.mWeight * (restPassage.mOpen * restPassage.mThrough)
        + listed.mWeight * (listedPassage.mOpen * listedPassage.mThrough);
    return Shadowed(light, whole > 0.0 ? min(seen / whole, 1.0) : 1.0,
        widerPenumbra(strataPenumbra(rest, rays, restPassage, footprint),
            strataPenumbra(listed, rays, listedPassage, footprint)));
}

/// The row of the lamp a stratum's ray reached, as the lists' pass takes it (`STAGE_LAMPS_SEEN`), or `LAMP_LIST_NONE`
/// where it held none or its ray was stopped.
uint seenLampOf(HeldLamps lamps, Passage passage)
{
    return passage.mOpen > 0.0 ? lamps.mRow : LAMP_LIST_NONE;
}

/// What a stratum's held lamp's lobe reflects once its ray answered `passage`, per unit of `specularModulation`.
vec3 lampLobe(HeldLamps lamps, Passage passage)
{
    return lamps.mLobe * (passage.mOpen * passage.mThrough);
}

/// What a solid the eye found sends back before its shadow rays are answered, and the rays: what
/// `seenSolidOf` makes a `SeenSolid` of once they are (`direct.comp`).
///
/// **What reaches it from everything that is not a light is its bounce, `BounceRun`'s**, a stage of its own
/// (`bounce.comp`, `landing.comp`).
///
/// **Everything but the rays' answers worked out first**, so only these and the rays stay live through the
/// traversals: a walk of steps kept the surface and the gather's record through each of them, and the stage
/// held 128 to 192 registers on RDNA 2.
///
/// **The gather is split** (`GatherRun::mSplit`), at the eye's own blue noise: the sky's source and the lamps
/// go to the shadow denoiser apart and not to the wavelet with the bounce, direct and indirect light apart as
/// NRD has them.
struct SolidLight
{
    /// The glow, `SplitLight::mRest`, and the sky's source's and the lamps' light as though their rays got
    /// through, `Shadowed::mLight`.
    vec3 mRest;
    vec3 mSky;
    vec3 mLamps;

    /// The lamps off the tile's list and the lamps on it (`weighLampStrata`), each as `HeldLamps` holds it, and
    /// what their rays and the sky's are asked of at their turns (`heldLampRay`, `skyLegAsk`).
    HeldLamps mRestLamps;
    HeldLamps mListedLamps;
    GatherRays mRays;

    /// The lobe's roughness, `SolidLook::mRoughness`.
    float mRoughness;

    /// What the sky's bit's penumbra is made of, as `seenSolidOf` makes it of its ray's occluder, beside the
    /// sky's source (`GatherRays::mSkyPicked`): how far a penumbra on this surface stretches toward it, and
    /// whether the bit is drawn among the sky's sources (`drawnAmong`); and the surface's footprint every
    /// penumbra is counted in.
    float mSkyStretch;
    bool mSkyDrawn;
    float mFootprint;
};

/// `surface`'s light before its rays, the solid the eye found at `pixel`, its lamps drawn in two strata by `list`.
SolidLight solidLightOf(Surface surface, uvec2 pixel, LampList list)
{
    // A path the eye sees, which no rate draws (`GatherRun::mPath`).
    GatherRun gather = gatherRunOf(pixelKey(pixel), SEED_LAMPS_EYE, PATH_SEEN, true, true);
    const Gloss gloss = glossOf(surface);
    startGather(gather, surface, gloss, pixel, list);

    SolidLight light;
    light.mRays = gather.mRays;
    // **Split, every lamp's light as though its ray got through, and each stratum's held lamp's bit**: Heitz et
    // al. 2018's ratio estimator a stratum, the unshadowed light exact and only its visibility drawn.
    light.mRest = seenGlowOf(surface);
    light.mSky = surface.mAlbedo * gather.mSkyDiffuse + gather.mSkySpecular;
    const vec3 unshadowed = gather.mKept.mUnshadowed + gather.mListed.mUnshadowed;
    vec3 restLight;
    vec3 listedLight;
    light.mRestLamps = heldLampsOf(
        gather.mKept, gather.mLampStretch, gather.mDarkening, unshadowed, surface, gloss, restLight);
    light.mListedLamps = heldLampsOf(
        gather.mListed, gather.mListedStretch, gather.mDarkening, unshadowed, surface, gloss, listedLight);
    light.mLamps = restLight + listedLight;
    light.mRoughness = solidLookOf(surface, gloss).mRoughness;

    light.mSkyStretch = gather.mSkyStretch;
    light.mSkyDrawn = drawnAmong(gather.mSkyCarried, gather.mSkyWeight);
    light.mFootprint = gather.mFootprint;
    // **The relief's own shadow on the sky's source's light** (`reliefLit`), as `heldLampsOf` lays it on each
    // stratum's.
    if (HAS_RELIEF && surface.mReliefSite.mMap != NO_TEXTURE)
    {
        const SkySource picked = skySourceAt(gather.mRays.mSkyPicked);
        light.mSky *= reliefLit(surface.mReliefSite, picked.mDirection, picked.mLimb);
    }

    return light;
}

/// What the solid at `pixel` sends back once its sky's passage answered `sky` and its strata's lamp rays `lamp`
/// and `listed`.
///
/// **What the translucent surfaces let through is drawn into the sky's bit**, open where its ray got through and
/// a draw of the pixel's falls under it (`SEED_SHADOW_THROUGH`), drawn here, past the rays: the bit's mean is then
/// the open half times the through, and the shadow denoiser filters a pane's shadow as it filters a penumbra. The
/// lamps' fraction takes it as it is (`shadowedLamps`).
///
/// **Each penumbra in the surface's own footprints**, which the denoiser's reach is counted in, and the whole
/// reach where the bit was drawn (its source carries less than all but the floor of its field's light), since
/// that bit is noise however hard its shadow.
SeenSolid seenSolidOf(SolidLight light, uvec2 pixel, Passage sky, Passage lamp, Passage listed)
{
    uint passing = randomSeed(pixelKey(pixel) + SEED_SHADOW_THROUGH);
    const bool skyPassed = randomNext(passing) < sky.mThrough;
    const float skyRadius
        = skyPenumbra(skySourceAt(light.mRays.mSkyPicked), sky.mOccluder) * light.mSkyStretch;

    SeenSolid seen;
    seen.mLight = SplitLight(light.mRest,
        Shadowed(light.mSky, sky.mOpen * (skyPassed ? 1.0 : 0.0),
            penumbraIn(light.mSkyDrawn || sky.mThrough < 1.0, skyRadius, light.mFootprint)),
        shadowedLamps(light.mLamps, light.mRestLamps, lamp, light.mListedLamps, listed, light.mRays, light.mFootprint));
    seen.mSpecular = lampLobe(light.mRestLamps, lamp) + lampLobe(light.mListedLamps, listed);
    seen.mRoughness = light.mRoughness;
    return seen;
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
    run.mDrawn = BounceDraw(vec3(0.0, 0.0, 1.0), vec3(0.0), false, BOUNCE_SPREAD);
    run.mWeight = vec3(0.0);
    run.mPosition = vec3(0.0);
    run.mBounceTraced = false;
    run.mBounceRay = noRay();
    run.mEscaped = vec3(0.0);
    return run;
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

    const vec3 weight = drawn.mWeight * sided * (1.0 / float(frame.mBounceRays));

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
            Cone(surface.mFootprint, drawn.mSpread), solidMask(frame.mRayMask), drawn.mSpecular);
}

/// What a bounce's landing sends back along it, by the bounce's `weight`, before any of its rays is
/// answered (`PathEndLight`): what arrives whatever they find, what each one's answer multiplies, whole,
/// and the rays.
///
/// **A room's fill whole, with no occlusion ray of its own**: the ray a landing would answer stands a wall
/// further from the eye than anything it could show, and dropping it saved 0.1 to 0.3 ms a frame and took
/// black pixels off the rooms the fill lights at no cost in noise
/// (`docs/research/2026-11-05-room-ambient.md`).
///
/// **Its glow is counted here, because this is the only path it takes**: nothing gives a glowing surface a
/// lamp of its own (`EMISSIVE_INTENSITY` says what measuring that showed), so a ray that lands on a mushroom
/// cap carries the cap's glow back to whatever sent it.
///
/// **A lamp's own model glows to nothing**, every point a bounce leaves having evaluated the lamps
/// (`INSTANCE_LAMP_BODY`).
///
/// **One visit with the path chosen, and not one per half**: a warp whose lanes drew both halves would run
/// them one after the other, and chosen at run time the diffuse half's hit asks the moons and finds they
/// weigh nought.

struct LandingLight
{
    /// What arrives whatever the rays find: the glow.
    vec3 mGlow;

    /// What arrives per unit of what each ray let through (`PathEndSeen`): the fill, whole and as
    /// the fill alike, and the sky's source and the held lamp, whole.
    vec3 mFill;
    vec3 mSky;
    vec3 mLamp;

    PathEndRays mRays;
};

/// @param landing the bounce's landing (`storedLandingOf`), its normal map unread.
///
/// **Its glow at the scene's own scale, whatever the exposure** (`SHOWN_WHITE` says why): `EMISSIVE_INTENSITY`, a
/// pane's `LAYER_GLOW_INTENSITY`, and a sheet `SUNLIT_WHITE`.
/// @param lobe whether the lobe drew the bounce (`BounceDraw::mSpecular`).
/// @param weight what light arriving along the bounce is worth (`StoredBounce::mWeight`).
/// @param seeds the sequences the landing draws from, its ray's (`bounceSeedsAt`).
LandingLight landingLightOf(Surface landing, bool lobe, uvec2 pixel, vec3 weight, BounceSeeds seeds)
{
    const bool lampBody = (instanceAt(landing.mInstance).mClass & INSTANCE_LAMP_BODY) != 0u;
    const float keep = lampBody ? 0.0 : 1.0;

    // **Its glow whole in what it emits, off its own albedo, and its light off its lobe made diffuse**
    // (`lobeAsDiffuse`): a landing is no picture, and its lobe held the landing's stage a tier of registers up
    // with a scene's maps on (`docs/research/2026-11-19-one-kernel-registers.md`). The glow taken here and not
    // past the light, which held it through the gather and took the landing's stage on a high-end NVIDIA laptop
    // GPU from 384 bytes of shared memory to 1408.
    //
    // **A pane glows at a layer's scale** (`LAYER_GLOW_INTENSITY`), by its material and not by a texel or a fade, so
    // a glow does not jump where an actor starts to fade.
    const bool pane = isTranslucent(materialAt(instanceAt(landing.mInstance).mMaterial));
    landing.mEmitted = keep * glowOf(landing, pane ? LAYER_GLOW_INTENSITY : EMISSIVE_INTENSITY, SUNLIT_WHITE);
    landing.mEmissiveColour = vec3(0.0);
    landing.mSheetAdded = vec3(0.0);
    landing = lobeAsDiffuse(landing);

    PathEndLight end
        = pathEndLightOf(landing, pixel, seeds.mLamps, seeds.mIndirect, lobe ? PATH_SEEN : PATH_INDIRECT);
    if (skyLights())
        addOccludedFill(end, landing, pixelKey(pixel) + seeds.mAmbient);
    else
        end.mFill = occludedAlbedo(landing, landing.mAmbientAlbedo) * pathEnd(landing.mPosition, 1.0);

    LandingLight light;
    light.mGlow = weight * landing.mEmitted;
    light.mFill = weight * end.mFill;
    light.mSky = weight * (landing.mAlbedo * end.mSkyDiffuse + end.mSkySpecular);
    light.mLamp = weight * (landing.mAlbedo * end.mLampDiffuse + end.mLampSpecular);
    light.mRays = end.mRays;
    return light;
}

/// What arrived, in the halves the channels keep. **The lobe takes the whole of it**: a reflection
/// is a picture of the world, and nothing in the rasterizer's sum reflects one by the ambient colour.
Bounce bounceOf(Arriving arriving, bool lobe)
{
    return lobe ? Bounce(vec3(0.0), vec3(0.0), arriving.mWhole) : Bounce(arriving.mWhole, arriving.mFill, vec3(0.0));
}

#endif
