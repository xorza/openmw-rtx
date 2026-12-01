#ifndef OPENMW_COMPONENTS_RTXVULKAN_SHADERS_LIB_GLOSS_GLSL
#define OPENMW_COMPONENTS_RTXVULKAN_SHADERS_LIB_GLOSS_GLSL

// The specular half of a surface: the lobe `brdf.h` states, taken at each light a surface is lit by and
// drawn for its bounce, and how much it reflects beside the diffuse half.
//
// **A surface with no reflectance has no specular half, and is not asked for one**: `glossOf` answers with
// one test, and in a scene with no map at all that test is the constant `HAS_MAPS` and the half compiles out.

#include "brdf.h"
#include "scene.h"
#include "basis.glsl"
#include "bindings.glsl"
#include "surface.glsl"
#include "turns.glsl"
#include "variants.glsl"

/// The lobe's two integrals at a cosine to the eye and a perceptual roughness: the table's four
/// nodes around the point blended by `brdf.h`'s lookup, which `Rtx::SpecularAlbedo::at` reads too.
vec2 specularAlbedoAt(float cosine, float roughness)
{
    const SpecularTableTaps taps = specularTableTaps(cosine, roughness);
    return specularTableBlend(taps, specularAlbedoCell(taps.mLeft, taps.mTop),
        specularAlbedoCell(taps.mRight, taps.mTop), specularAlbedoCell(taps.mLeft, taps.mBottom),
        specularAlbedoCell(taps.mRight, taps.mBottom));
}

/// What a glossy surface is to every light it is lit by, worked out once per surface: the lobe
/// depends on the light only through its direction.
struct Gloss
{
    /// Whether there is a specular half at all: a reflectance, and a lobe normal that faces the ray,
    /// which fails only where the plane itself is met edge-on.
    bool mGlossy;

    /// The shading normal tilted until it faces the eye, which the lobe is evaluated about.
    ///
    /// **Toward the plane, and not dropped where it leans away**: dropping the lobe there switches it off along
    /// the curve where the lean crosses the ray, a hard edge in the reflection. The diffuse half keeps the
    /// normal as it was.
    vec3 mNormal;
    vec3 mToEye;
    float mToEyeCosine;

    /// `F0` and `F90`, `specularEdge`'s.
    vec3 mReflectance;
    float mEdge;

    float mAlpha;

    /// `specularCompensation`: the energy one scattering event loses, put back.
    vec3 mCompensation;

    /// The directional albedo the lobe reflects toward the eye, compensated: what `bounceDraw`
    /// weighs the lobe by against the diffuse albedo.
    vec3 mAlbedo;

    /// The surface's diffuse albedo, `Surface::mAlbedo`: what a light's weight reads beside the lobe
    /// (`surfaceCandidate`), carried here because every asker of the one asks the other.
    vec3 mDiffuse;
};

/// The surface's specular half, or a record whose `mGlossy` is false.
Gloss glossOf(Surface surface)
{
    Gloss gloss;
    gloss.mGlossy = false;
    gloss.mNormal = surface.mNormal;
    gloss.mToEye = -surface.mIncident;
    gloss.mToEyeCosine = dot(surface.mNormal, gloss.mToEye);
    gloss.mReflectance = surface.mSpecular;
    gloss.mEdge = 0.0;
    gloss.mAlpha = 1.0;
    gloss.mCompensation = vec3(1.0);
    gloss.mAlbedo = vec3(0.0);
    gloss.mDiffuse = surface.mAlbedo;

    if (!HAS_MAPS || !(brightest(surface.mSpecular) > 0.0))
        return gloss;

    gloss.mNormal = facingRay(surface.mNormal, surface.mGeometric, surface.mIncident);
    gloss.mToEyeCosine = dot(gloss.mNormal, gloss.mToEye);
    if (!(gloss.mToEyeCosine > 0.0))
        return gloss;

    gloss.mGlossy = true;
    gloss.mEdge = specularEdge(surface.mSpecular.g);
    gloss.mAlpha = ggxAlpha(surface.mRoughness);

    const vec2 table = specularAlbedoAt(gloss.mToEyeCosine, surface.mRoughness);
    gloss.mCompensation = specularCompensation(surface.mSpecular, table.y);
    gloss.mAlbedo = specularAlbedoOf(surface.mSpecular, gloss.mEdge, table.x, table.y) * gloss.mCompensation;

    return gloss;
}

/// `surface` with its lobe made diffuse, for a hit that shades no lobe of its own: the directional albedo `E` the
/// lobe reflects toward the eye, compensated (`Gloss::mAlbedo`), in the diffuse albedo, and no reflectance left,
/// so `glossOf` answers no lobe in one test and a caller that folds every surface it shades compiles none.
///
/// **What the lobe sent back under light from every side alike, in the diffuse half**, its direction lost: as
/// Unreal's surface cache takes every hit as diffuse with a metal's reflectance added to its diffuse colour
/// (`EnvBRDFApproxFullyRough`), but at the hit's own roughness and cosine, off the lobe's own table.
///
/// **The diffuse half keeps what the lobe did not reflect**, `albedo * (1 - E) + E`, so no surface sends back
/// more than it met (`docs/architecture.md`, "A landing's diffuse half keeps what its lobe did not reflect"). The
/// ambient albedo is left as it is, since no lobe takes the fill.
Surface lobeAsDiffuse(Surface surface)
{
    const vec3 lobe = glossOf(surface).mAlbedo;
    surface.mAlbedo = surface.mAlbedo * (1.0 - lobe) + lobe;
    surface.mSpecular = vec3(0.0);
    return surface;
}

/// Schlick's Fresnel term at `halfway`: the share of light the lobe reflects there, and the share
/// the diffuse half does not get — glTF's `(1 - F)`.
vec3 fresnelAt(Gloss gloss, vec3 halfway)
{
    return fresnelSchlick(gloss.mReflectance, gloss.mEdge, schlickWeight(dot(gloss.mToEye, halfway)));
}

/// What the lobe makes of light arriving along one direction.
struct Reflection
{
    /// `F D V (n.l)`, compensated: what a unit of irradiance square to the light sends to the eye.
    vec3 mLobe;

    /// The Fresnel term at the half vector, which is the share of that light the diffuse half does
    /// not get: glTF's `(1 - F)` on the diffuse.
    vec3 mFresnel;
};

/// The lobe at a light whose centre stands along `towards` and whose disc is `sine` across, as the sine of
/// its half angle.
///
/// **The highlight is the source's size** (Karis 2013): the lobe is taken toward the representative point and
/// scaled by `(α / α′)²`, `α′ = saturate(α + sine / 3)` (his equations 10 and 14).
///
/// @param side which side of the surface a light has to stand on, as `litCosine`'s argument: a normal map
///        does not move a light through the surface. Asked of the centre.
Reflection reflectionAt(Gloss gloss, vec3 side, vec3 towards, float sine)
{
    if (!(dot(side, towards) > 0.0))
        return Reflection(vec3(0.0), vec3(0.0));

    // The mirror direction rotated into the disc: whole where it falls inside, and to the disc's rim
    // toward it otherwise.
    const vec3 mirror = reflect(-gloss.mToEye, gloss.mNormal);
    const float cosine = sqrt(max(1.0 - sine * sine, 0.0));
    const float along = dot(mirror, towards);
    const vec3 across = mirror - towards * along;
    const float acrossLength = length(across);
    const vec3 nearest = along >= cosine ? mirror
        : acrossLength > 0.0          ? towards * cosine + across * (sine / acrossLength)
                                      : towards;

    const float toLight = dot(gloss.mNormal, nearest);
    if (!(toLight > 0.0))
        return Reflection(vec3(0.0), vec3(0.0));

    // Never nought: the alpha is held above `ROUGHNESS_FLOOR`'s square (`ggxAlpha`).
    const float widened = clamp(gloss.mAlpha + sine / 3.0, 0.0, 1.0);
    const float normalisation = (gloss.mAlpha / widened) * (gloss.mAlpha / widened);

    const vec3 halfway = normalize(gloss.mToEye + nearest);
    const vec3 fresnel = fresnelAt(gloss, halfway);
    const float lobe = ggxDistribution(gloss.mAlpha, max(dot(gloss.mNormal, halfway), 0.0))
        * smithVisibility(gloss.mAlpha, gloss.mToEyeCosine, toLight) * toLight * normalisation;

    return Reflection(fresnel * gloss.mCompensation * lobe, fresnel);
}

/// A direction the lobe reflects the eye's ray into, and what light arriving along it is worth.
struct LobeSample
{
    vec3 mTowards;

    /// `F G2 / G1`, compensated and times `boundedWeight`: the lobe over the density it was drawn by. Nought where the
    /// reflection leaves below the shading normal's horizon, which no light arrives from.
    vec3 mWeight;
};

/// A direction drawn from the lobe by the facets the eye sees, `visibleNormal`, about the shading normal.
///
/// @param draw two numbers in `[0, 1)`: the facet's height on the cap, then its azimuth.
LobeSample lobeSample(Gloss gloss, vec2 draw)
{
    const TangentFrame around = frameAbout(gloss.mNormal);
    const vec3 tangent = around.mTangent;
    const vec3 bitangent = around.mBitangent;
    const vec3 eye = vec3(dot(gloss.mToEye, tangent), dot(gloss.mToEye, bitangent), gloss.mToEyeCosine);

    // **Bounded** (`boundedCap`): no draw is spent on a facet that reflects the eye under the
    // horizon, and each weighs the bounded density's share of the whole cap's.
    const float bound = boundedCap(eye, gloss.mAlpha);
    const vec3 facet = visibleNormal(eye, gloss.mAlpha, draw.x, phasorAt(draw.y), bound);
    const vec3 halfway = tangent * facet.x + bitangent * facet.y + gloss.mNormal * facet.z;

    LobeSample sampled;
    sampled.mTowards = reflect(-gloss.mToEye, halfway);
    sampled.mWeight = vec3(0.0);

    const float toLight = dot(gloss.mNormal, sampled.mTowards);
    if (!(toLight > 0.0))
        return sampled;

    sampled.mWeight = fresnelAt(gloss, halfway) * gloss.mCompensation
        * (smithShadowingGivenMasking(gloss.mAlpha, gloss.mToEyeCosine, toLight)
            * boundedWeight(eye, gloss.mAlpha, bound));

    return sampled;
}

#endif
