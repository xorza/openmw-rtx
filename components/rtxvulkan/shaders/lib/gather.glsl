#ifndef OPENMW_COMPONENTS_RTXVULKAN_SHADERS_LIB_GATHER_GLSL
#define OPENMW_COMPONENTS_RTXVULKAN_SHADERS_LIB_GATHER_GLSL

// The direct sources a lit surface can ask about, the sky's and the lamps', worked out but for their rays'
// answers: what a path's end composes (`pathend.glsl`) and the solid the direct stage lights splits
// (`solid.glsl`).

#include "brdf.h"
#include "camera.h"
#include "colour.h"
#include "look.h"
#include "scene.h"
#include "bindings.glsl"
#include "frame.glsl"
#include "gloss.glsl"
#include "lights.glsl"
#include "random.glsl"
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
/// (`.notes/research/2026-11-15-radv-wave-tiers.md`).
struct GatherRays
{
    /// The shaded point, its lift (`Surface::mLift`) and the step off the triangle it stands on (`stepOf`), which a
    /// ray toward each source leaves from (`gatherLeaving`). **The lift whole and not a point a source**: the sky's and
    /// each held lamp's lifted point held through a stage's traversals took `direct` a tier of registers up on AMD's
    /// drivers (`.notes/research/2026-11-24-direct-registers.md`).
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

    /// Whether the sky's source and the lamps' diffuse half are handed back apart, `mSky` and the
    /// reservoir's unshadowed sum and what is beside each, for the shadow denoiser (`CHANNEL_SHADOWED`,
    /// `CHANNEL_LAMPED`): the solid the direct stage lights splits, and a path's end, the pane and the bounce
    /// compose. **A split gather's shadow rays take their draws from the tile at the pixel**
    /// (`STREAM_SUN_DISC`), and its sky's pick (`STREAM_SKY_PICK`).
    bool mSplit;

    /// What a flame is worth to whoever the light is for, which a lamp's own model is lit under (`lampHeld`): the eye's
    /// `shownWhite`, and a bounce's `SUNLIT_WHITE`, which carries an added texel at the scene's own scale whatever the
    /// exposure.
    float mFlameWhite;

    /// The sky's sources as the start weighed them, in one shape either way (`SkyTerm`): unsplit, their
    /// estimate under the one ray; split, every source's light as though the ray got through. And how far a
    /// penumbra on this surface stretches toward the drawn source (`GatherRays::mSkyPicked`).
    SkyTerm mSky;
    float mSkyStretch;

    /// The lamp the reservoir held, what the darkening lamps take off, and how far a penumbra on this
    /// surface stretches toward the held lamp. **Split, the lamps off the tile's list alone**, and the
    /// same of the lamps on it beside: `weighLampStrata`. Unsplit, every lamp, and the listed reservoir
    /// weighs nothing.
    Reservoir mKept;
    vec3 mDarkening;
    float mLampStretch;
    Reservoir mListed;
    float mListedStretch;

    /// What its rays are asked of.
    GatherRays mRays;
};

GatherRun gatherRunOf(uint key, uint lamps, uint path, bool split, float flameWhite)
{
    GatherRun run;
    run.mKey = key;
    run.mLamps = lamps;
    run.mPath = path;
    run.mSplit = split;
    run.mFlameWhite = flameWhite;
    run.mSky = SkyTerm(vec3(0.0), vec3(0.0), vec3(0.0));
    run.mSkyStretch = 1.0;
    run.mKept = noLamps();
    run.mDarkening = vec3(0.0);
    run.mLampStretch = 1.0;
    run.mListed = noLamps();
    run.mListedStretch = 1.0;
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

    // **A split gather takes its draws from the tile**, the pick here (`STREAM_SKY_PICK`) and its rays' at their
    // turns (`direct.comp`), and the sequence steps past the hashed ones all the same, so the reservoir's draws
    // stay where they were.
    uint state = randomSeed(run.mRays.mSequence);
    const float skyHashed = hashedGatherDraws(state).mSkyPick;
    const float skyPick = split ? randomAt(pixel, STREAM_SKY_PICK) : skyHashed;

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
    const bool lampBody = (instanceAt(surface.mInstance).mClass & INSTANCE_LAMP_BODY) != 0u;
    const float perWhite = lampBody ? 1.0 / run.mFlameWhite : 0.0;
    // **Every lamp at a split hit, a stratum each, whose unshadowed sums must be exact, and a fixed count of
    // candidates everywhere else** (`VisibilityConstants::mLampCandidates`): a path's far end and a pane cost what
    // a lamp-dense cell costs only where it is seen.
    if (split)
        weighLampStrata(listed, kept, state, position, facing, gloss, surface.mLampLit, perWhite, list);
    else
        weighLamps(kept, state, position, facing, gloss, surface.mLampLit, perWhite, frame.mLampCandidates);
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
    run.mDarkening = darkeningAt(position, facing, surface.mLampLit && (kept.mWeight > 0.0 || listed.mWeight > 0.0));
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

    // **A source under `mShadowFloor` of the sky's weight is never the one drawn**: its light
    // is in the sum below, and it takes the drawn source's ray.
    const float skyWeight = sun.mLight.mWeight + masser.mLight.mWeight + secunda.mLight.mWeight;
    const float minor = frame.mShadowFloor * skyWeight;
    const WeightedPick pick = pickByWeight(drawable(sun.mLight.mWeight, minor), drawable(masser.mLight.mWeight, minor),
        drawable(secunda.mLight.mWeight, minor), skyPick);

    if (pick.mTotal > 0.0)
    {
        const SkyChoice picked = pick.mIndex == 0u ? sun : (pick.mIndex == 1u ? masser : secunda);

        // Split, the rays' own bit is handed back and the rest of the estimate is made as though they got
        // through: the product of the two is the estimate unsplit, and the bit is what a denoiser filters
        // in its place.
        //
        // The pick's index is the source's id: `pickByWeight` was handed the three in their ids' order.
        //
        // **The nearest occluder where the bit is the source's own** and not drawn among the sky's sources
        // (`drawnAmong`), by what the source carries of the sky's light: its weight over every source's, the
        // minor ones counted against it.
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
            run.mSky = joinedTerms(joinedTerms(sunTerm, masserTerm, 1.0), secundaTerm, 1.0);
            run.mSkyStretch = receiverStretch(planeCosine(facing, picked.mSky.mDirection));
        }
        else
        {
            const SkyTerm minors = joinedTerms(
                joinedTerms(scaledTerm(sunTerm, minorWeight(sun.mLight.mWeight, minor)), masserTerm,
                    minorWeight(masser.mLight.mWeight, minor)),
                secundaTerm, minorWeight(secunda.mLight.mWeight, minor));
            run.mSky = joinedTerms(minors, pickedTerm, pick.mWhole ? 1.0 : 1.0 / pick.mChance);
        }
    }
}

/// Whether a split gather's sky's bit is drawn among the sky's sources (`drawnAmong`), which is where its ray
/// was asked of any occluder and not of the nearest (`GatherRays::mSkyNearest`). False where no sky was asked.
bool skyDrawn(GatherRays rays)
{
    return rays.mSkyAsked && !rays.mSkyNearest;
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

    const SkyPassageRun passage
        = skyPassageRunOf(rays.mSkyPicked, from, rays.mStep, skyBentPath(rays, from), draw, rays.mSkyNearest);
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

#endif
