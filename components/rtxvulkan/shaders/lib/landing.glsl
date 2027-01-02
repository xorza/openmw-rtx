#ifndef OPENMW_COMPONENTS_RTXVULKAN_SHADERS_LIB_LANDING_GLSL
#define OPENMW_COMPONENTS_RTXVULKAN_SHADERS_LIB_LANDING_GLSL

// What a bounce's landing sends back along it (`landing.comp`).

#include "brdf.h"
#include "camera.h"
#include "colour.h"
#include "look.h"
#include "scene.h"
#include "bindings.glsl"
#include "frame.glsl"
#include "gloss.glsl"
#include "pathend.glsl"
#include "random.glsl"
#include "response.glsl"
#include "traversal.glsl"

/// What a bounce's landing sends back along it, by the bounce's `weight`, before any of its rays is
/// answered (`PathEndLight`): what arrives whatever they find, what each one's answer multiplies, whole,
/// and the rays.
///
/// **A room's fill whole, with no occlusion ray of its own**: the ray a landing would answer stands a wall
/// further from the eye than anything it could show, and dropping it saved 0.1 to 0.3 ms a frame and took
/// black pixels off the rooms the fill lights at no cost in noise
/// (`.notes/research/2026-11-05-room-ambient.md`).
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
    // with a scene's maps on (`.notes/research/2026-11-19-one-kernel-registers.md`). The glow taken here and not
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

    PathEndLight end = pathEndLightOf(
        landing, pixel, seeds.mLamps, seeds.mIndirect, lobe ? PATH_SEEN : PATH_INDIRECT, SUNLIT_WHITE);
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

#endif
