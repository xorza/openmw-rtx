#ifndef OPENMW_COMPONENTS_RTXVULKAN_SHADERS_LIB_RESPONSE_GLSL
#define OPENMW_COMPONENTS_RTXVULKAN_SHADERS_LIB_RESPONSE_GLSL

// What a surface is to the filter and the composite beside its light: the albedos they multiply back by, its
// lobe's modulation, its lift and its glow.

#include "colour.h"
#include "look.h"
#include "scene.h"
#include "bindings.glsl"
#include "frame.glsl"
#include "gloss.glsl"
#include "records.glsl"
#include "sharedexponent.glsl"
#include "surface.glsl"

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

#endif
