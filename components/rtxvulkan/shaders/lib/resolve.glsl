#ifndef OPENMW_COMPONENTS_RTXVULKAN_SHADERS_LIB_RESOLVE_GLSL
#define OPENMW_COMPONENTS_RTXVULKAN_SHADERS_LIB_RESOLVE_GLSL

// A pixel's light resolved from the channels behind a filter, for the two modules that do it:
// `composite.comp`, and the cascade's last level where it composes (`atrouscompose.comp`). The
// including module declares the images by the names below, where its own bindings put them.

#include "shared/composite.h"
#include "shared/shadow.h"
#include "colour.h"
#include "gbuffer.h"
#include "look.h"

#include "upscalemasks.glsl"

/// The picture a pixel's channels make: what the trace resolved on its own, the bounce with the surface's
/// albedos multiplied back in, the sky's source and the lamps each by how much of it got through, the
/// lobe's light, what was drawn for the see-through layers with theirs, and what Night-Eye adds.
///
/// The fill by the albedos' difference, over the whole bounce by the diffuse one: `albedo × (indirect -
/// fill) + ambientAlbedo × fill` written so a surface whose two albedos are one adds nought to the bounce it
/// had, the same bits and not the same sum rounded another way.
///
/// One function for the two places, which must meet to the bit: a frame the trace composed and the same
/// frame the composite composed from a filter's first frame are one picture.
///
/// @param indirect,fill `CHANNEL_INDIRECT` and `CHANNEL_FILL`, or the cascade's means of both.
/// @param shadowed,shadow `CHANNEL_SHADOWED`'s light, and its ray's own bit where nothing filters
///        it or the shadow denoiser's answer where something does.
/// @param lamped,lampShadow the same for the lamps, `CHANNEL_LAMPED`.
/// @param paneAlbedo,pane `CHANNEL_PANE_ALBEDO`, and `CHANNEL_PANE` or the pane filter's mean.
/// @param lifted `CHANNEL_LIFT`: unfiltered, since nothing in it is noise.
vec3 composedLight(vec3 direct, vec3 albedo, vec3 indirect, vec3 ambientAlbedo, vec3 fill, vec3 shadowed,
    float shadow, vec3 lamped, float lampShadow, vec3 specular, vec3 paneAlbedo, vec3 pane, vec3 lifted)
{
    return direct + albedo * indirect + (ambientAlbedo - albedo) * fill + shadowed * shadow + lamped * lampShadow
        + specular + paneAlbedo * pane + lifted;
}

/// The picture at the pixel stored at `stored`: `directLight` with the bounce and its fill multiplied back by
/// their albedos, each shadowed source by what got through (the shadow denoiser's answer where its field ran,
/// `COMPOSITE_SHADOWED_*` in `shadowedFields`, else the sky's ray's own bit and the lamps' own share,
/// `CHANNEL_LAMPED_SHARE`), the lobe's light where a surface can have one (`lobed`), the layers', and Night-Eye's
/// lift.
///
/// **The lamps' share is floored at nought where it was filtered and kept as it was drawn where not**, whose mean is
/// the light only with what a draw put below nought: a picture shown off one floors the pixel's whole light
/// (`composite.comp`).
vec3 resolvedLight(ivec2 stored, vec3 directLight, vec3 bounce, vec3 fillShare, uint shadowedFields, uint lobed)
{
    const vec4 sky = imageLoad(shadowed, stored);
    const vec4 lamps = imageLoad(lamped, stored);
    const float skySeen = (shadowedFields & COMPOSITE_SHADOWED_SKY) != 0u ? uintBitsToFloat(imageLoad(shadow, stored).r)
                                                                          : float(shadowOpen(sky.a));
    const float lampSeen = (shadowedFields & COMPOSITE_SHADOWED_LAMPS) != 0u
        ? max(unpackLampedShare(uintBitsToFloat(imageLoad(lampShadow, stored).r), lobed != 0u), 0.0)
        : unpackLampedShare(imageLoad(lampedShare, stored).r, lobed != 0u);
    const vec3 lobe = lobed != 0u ? imageLoad(specular, stored).rgb * imageLoad(specularAlbedo, stored).rgb : vec3(0.0);
    return composedLight(directLight, imageLoad(albedo, stored).rgb, bounce, imageLoad(ambientAlbedo, stored).rgb,
        fillShare,
        sky.rgb, skySeen, lamps.rgb, lampSeen, lobe, imageLoad(paneAlbedo, stored).rgb, imageLoad(pane, stored).rgb,
        imageLoad(lift, stored).rgb);
}

#endif
