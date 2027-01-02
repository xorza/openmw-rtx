#ifndef OPENMW_COMPONENTS_RTXVULKAN_SHADERS_LIB_SOLID_GLSL
#define OPENMW_COMPONENTS_RTXVULKAN_SHADERS_LIB_SOLID_GLSL

// The light of the solid the eye found, as the direct stage gathers it: split, its sky's source and its lamps'
// two strata each with a bit of its own for the shadow denoiser.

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
#include "shadowed.glsl"
#include "sky.glsl"
#include "texturing.glsl"
#include "traversal.glsl"

/// What a solid the eye found sends back, in the channels' pieces, but its bounce: `BounceRun`'s,
/// which `bounce.comp` traces.
struct SeenSolid
{
    /// The sky's source and the lamps, each as though its rays got through, with what of it got through and its
    /// penumbra: `CHANNEL_SHADOWED` and `CHANNEL_LAMPED`. The glow is the stage's, stored ahead of the gather.
    Shadowed mSky;
    Shadowed mLamps;

    /// What the lobe reflects of the lamps, per unit of `SurfaceResponse::mSpecular`: `CHANNEL_SPECULAR` with
    /// the lobe's roughness beside it (`SolidLook::mRoughness`), to which the bounce adds its own.
    vec3 mSpecular;
};

/// What a solid is in the filter's terms beside its light, and its lobe's perceptual roughness or
/// `SPECULAR_NO_LOBE`, out of the surface and its gloss (`glossOf`) alone: what the direct stage writes of the
/// solid whose light it gathers (`direct.comp`).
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
/// ray's answer needs**, since they stand through every traversal of the direct stage: how much light its ray takes off
/// the lamps' where it is stopped, as a luminance (`shadowedLamps`); the held lamp's lobe per unit of
/// `specularModulation`, its share in; what the penumbra is made of — the held lamp's shadow radius stretched as a
/// penumbra on this surface stretches toward it, and whether its bit is drawn among its stratum's lamps
/// (`drawnAmong`), its distance measured past the rays (`heldLampDistance`); and the held lamp's row of the light
/// table, `LAMP_LIST_NONE` where it held none, which the ray is asked of at its turn (`heldLampRay`).
struct HeldLamps
{
    float mWeight;
    vec3 mLobe;
    float mStretchedRadius;
    bool mDrawn;
    uint mRow;
};

/// Where the stratum `kept`'s held lamp stands from `position`, as the relief's own shadow asks a light
/// (`reliefLit`): the unit way toward it, and the sine of half the angle it subtends. Nought where the stratum
/// held none, whose row is not read: a picture no lamp lights may have no row.
vec4 heldLampToward(Reservoir kept, vec3 position)
{
    if (!(kept.mWeight > 0.0))
        return vec4(0.0);

    const GpuLight lamp = lightAt(kept.mLamp);
    const vec3 toLamp = lamp.mPosition - position;
    return vec4(normalize(toLamp), lamp.mShadowRadius / max(length(toLamp), lamp.mShadowRadius));
}

/// The stratum `kept` weighed on `surface` and its `gloss`: its unshadowed light less its share of what the
/// darkening lamps take off every lamp's (`darkening` of `unshadowed`, the strata's sum), and its held lamp's lobe,
/// each under the relief's own shadow toward the held lamp, the light into `light`.
///
/// @param relief what the relief's own shadow leaves of the held lamp (`reliefLit` of `heldLampToward`), one
///        where no relief stands. **Whole and not drawn into a bit**, so the shadow filter blurs no shadow the
///        size of a texel: the held lamp's over every lamp of its stratum, as the ratio estimator weighs their
///        light by its ray.
HeldLamps heldLampsOf(Reservoir kept, float stretch, vec3 darkening, vec3 unshadowed, Surface surface, Gloss gloss,
    float relief, out vec3 light)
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
        lamps.mStretchedRadius = lightAt(kept.mLamp).mShadowRadius * stretch;
        light *= relief;
        lobe *= relief;
    }
    lamps.mWeight = dot(light, LUMINANCE_WEIGHTS);
    lamps.mLobe = lobe;

    // **The stratum's light, times how many times its odds the held lamp's share of that light is**: a stopped ray
    // takes off the light of a lamp the draw found that often, so the mean over the draws takes off what is stopped,
    // whatever they were drawn by. One where the surface has no lobe, since the draw then weighs the lamps by this
    // light, and one to the bit where the stratum is of one lamp.
    //
    // **The held lamp's share of its weight less its lobe's** (`surfaceCandidate`), and not of the light it was offered
    // with, which nothing else reads past the draw: held to here for this, the kernel stood at 137 vector registers
    // under Mesa's AMD driver for 126.
    if (gloss.mGlossy && kept.mWeight < kept.mTotal)
    {
        const float spread = dot(kept.mUnshadowed * gloss.mDiffuse, LUMINANCE_WEIGHTS);
        const float held = max(kept.mWeight - dot(kept.mSpecular, LUMINANCE_WEIGHTS), 0.0);
        lamps.mWeight *= spread > 0.0 ? heldShare(kept) * (held / spread) : 1.0;
    }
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
/// (`.notes/research/2026-11-24-direct-registers.md`).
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
///
/// **Counted by what was stopped where a surface can have a lobe**, over the light itself: a stratum then weighs what
/// a stopped ray takes off and not its light, so the light's luminance is the whole.
Shadowed shadowedLamps(vec3 light, HeldLamps rest, Passage restPassage, HeldLamps listed, Passage listedPassage,
    GatherRays rays, float footprint)
{
    const float restThrough = restPassage.mOpen * restPassage.mThrough;
    const float listedThrough = listedPassage.mOpen * listedPassage.mThrough;

    float share = 1.0;
    if (HAS_MAPS)
    {
        const float whole = dot(light, LUMINANCE_WEIGHTS);
        const float stopped = rest.mWeight * (1.0 - restThrough) + listed.mWeight * (1.0 - listedThrough);
        share = whole > 0.0 ? 1.0 - stopped / whole : 1.0;

        // **Nought where both strata were stopped**, whose two luminances and their sum's round apart by six steps of
        // a float at the most: the bit beside the share says whether any light got through.
        share = abs(share) < 1.0 / 1048576.0 ? 0.0 : share;
    }
    else
    {
        const float whole = rest.mWeight + listed.mWeight;
        const float seen = rest.mWeight * restThrough + listed.mWeight * listedThrough;
        share = whole > 0.0 ? min(seen / whole, 1.0) : 1.0;
    }
    return Shadowed(light, share,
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
    /// The sky's source's and the lamps' light as though their rays got through, `Shadowed::mLight`.
    vec3 mSky;
    vec3 mLamps;

    /// The lamps off the tile's list and the lamps on it (`weighLampStrata`), each as `HeldLamps` holds it, and
    /// what their rays and the sky's are asked of at their turns (`heldLampRay`, `skyLegAsk`).
    HeldLamps mRestLamps;
    HeldLamps mListedLamps;
    GatherRays mRays;

    /// What the sky's bit's penumbra is made of, as `seenSolidOf` makes it of its ray's occluder, beside the
    /// sky's source and whether its bit is drawn among the sky's sources (`GatherRays::mSkyPicked`,
    /// `skyDrawn`): how far a penumbra on this surface stretches toward it.
    float mSkyStretch;
};

/// `surface`'s light before its rays, the solid the eye found at `pixel`, its lamps drawn in two strata by `list`.
///
/// @param gloss the surface's specular half (`glossOf`), which its stage made once for its look and this.
SolidLight solidLightOf(Surface surface, Gloss gloss, uvec2 pixel, LampList list)
{
    // A path the eye sees, which no rate draws (`GatherRun::mPath`).
    GatherRun gather = gatherRunOf(pixelKey(pixel), SEED_LAMPS_EYE, PATH_SEEN, true, shownWhite());
    startGather(gather, surface, gloss, pixel, list);

    SolidLight light;
    light.mRays = gather.mRays;
    // **Split, every lamp's light as though its ray got through, and each stratum's held lamp's bit**: Heitz et
    // al. 2018's ratio estimator a stratum, the unshadowed light exact and only its visibility drawn.
    light.mSky = surface.mAlbedo * (gather.mSky.mDiffuse - gather.mSky.mTaken) + gather.mSky.mSpecular;
    const vec3 unshadowed = gather.mKept.mUnshadowed + gather.mListed.mUnshadowed;

    // **The relief's own shadow on the sky's source's light and each stratum's held lamp's** (`reliefLit`), the
    // three by one march's code.
    vec3 relief = vec3(1.0);
    if (HAS_RELIEF && surface.mReliefSite.mMap != NO_TEXTURE)
    {
        const SkySource picked = skySourceAt(gather.mRays.mSkyPicked);
        const vec4 rest = heldLampToward(gather.mKept, surface.mPosition);
        const vec4 listed = heldLampToward(gather.mListed, surface.mPosition);
        relief = reliefLit(surface.mReliefSite, mat3(picked.mDirection, rest.xyz, listed.xyz),
            vec3(picked.mLimb, rest.w, listed.w));
    }
    light.mSky *= relief.x;

    vec3 restLight;
    vec3 listedLight;
    light.mRestLamps = heldLampsOf(
        gather.mKept, gather.mLampStretch, gather.mDarkening, unshadowed, surface, gloss, relief.y, restLight);
    light.mListedLamps = heldLampsOf(gather.mListed, gather.mListedStretch, gather.mDarkening, unshadowed, surface,
        gloss, relief.z, listedLight);
    light.mLamps = restLight + listedLight;

    light.mSkyStretch = gather.mSkyStretch;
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
///
/// @param footprint the surface's, `Surface::mFootprint`.
SeenSolid seenSolidOf(SolidLight light, float footprint, uvec2 pixel, Passage sky, Passage lamp, Passage listed)
{
    uint passing = randomSeed(pixelKey(pixel) + SEED_SHADOW_THROUGH);
    const bool skyPassed = randomNext(passing) < sky.mThrough;
    const float skyRadius
        = skyPenumbra(skySourceAt(light.mRays.mSkyPicked), sky.mOccluder) * light.mSkyStretch;

    SeenSolid seen;
    seen.mSky = Shadowed(light.mSky, sky.mOpen * (skyPassed ? 1.0 : 0.0),
        penumbraIn(skyDrawn(light.mRays) || sky.mThrough < 1.0, skyRadius, footprint));
    seen.mLamps
        = shadowedLamps(light.mLamps, light.mRestLamps, lamp, light.mListedLamps, listed, light.mRays, footprint);
    seen.mSpecular = lampLobe(light.mRestLamps, lamp) + lampLobe(light.mListedLamps, listed);
    return seen;
}

#endif
