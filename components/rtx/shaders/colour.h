#ifndef OPENMW_COMPONENTS_RTX_SHADERS_COLOUR_H
#define OPENMW_COMPONENTS_RTX_SHADERS_COLOUR_H

#include "hosttypes.h"
#include "look.h"
#include "portable.h"

#ifdef RTX_HOST
namespace Rtx::Shaders
{
#endif

    /// How this renderer weighs a colour into a brightness: Rec. 709, which is what these primaries
    /// are.
    ///
    /// **Shared because two shaders decide something by it**, and weights that disagreed would be two
    /// ideas of which of two things is brighter: the exposure histogram measures the frame with it,
    /// and the trace asks whether the sprites over a pixel put more light into it than the surface
    /// behind them left.
    const vec3 LUMINANCE_WEIGHTS = vec3(0.2126f, 0.7152f, 0.0722f);

    /// One channel of a colour carried toward its luminance: nought gives the luminance, one the
    /// channel, and past one the channel further from it — `TONE_SATURATION`'s grade.
    ///
    /// **Two products, so that one gives the channel back to the bit.** The usual
    /// `luminance + saturation * (channel - luminance)` rounds twice there. Held at nought past one,
    /// where a channel under the luminance is carried below nothing.
    RTX_SHADER float saturatedChannel(float channel, float luminance, float saturation)
    {
        const float carried = channel * saturation + luminance * (1.0f - saturation);
        return saturation > 1.0f ? max(carried, 0.0f) : carried;
    }

    /// What a colour of `luminance` is multiplied by to put it `contrast` times as many stops from
    /// `EXPOSURE_KEY` — `TONE_CONTRAST`'s grade.
    ///
    /// **A contrast of one is one without the power**, which a device evaluates to a bound and not
    /// exactly, so a contrast of one changes no picture. Nothing is moved under the smallest normal
    /// float either, which a device may flush to nought — and the logarithm of nought is an infinity
    /// the power turns into a NaN.
    RTX_SHADER float contrastScale(float luminance, float contrast)
    {
        const float smallestNormal = 1.17549435e-38f;
        if (contrast == 1.0f || !(luminance >= smallestNormal))
            return 1.0f;

        return exp2((contrast - 1.0f) * log2(luminance / EXPOSURE_KEY));
    }

    /// The sRGB transfer curve, linear radiance to what a display expects of a byte. The piecewise
    /// form and not the 2.2 approximation, which differs by several per cent in the darks.
    ///
    /// **Per component, and a ternary rather than a vector select.** GLSL picks a side with `mix`
    /// over a `bvec3`, which the host has no spelling for. A select with a boolean weight picks a
    /// side rather than blending toward one. The host's `Rtx::toEncoded` is this, clamped.
    RTX_SHADER float encodeSrgb(float linear)
    {
        if (linear <= 0.0031308f)
            return linear * 12.92f;

        return 1.055f * pow(max(linear, 0.0f), 1.0f / 2.4f) - 0.055f;
    }

    /// The curve the other way: a stored value back to the linear radiance it stands for, which is
    /// what a sampler does to a display-encoded texel and what a dispatch reading the bytes through
    /// a `UNORM` view has to do itself. The host's `Rtx::toLinear` is this, off a table for bytes.
    RTX_SHADER float decodeSrgb(float encoded)
    {
        if (encoded <= 0.04045f)
            return encoded / 12.92f;

        return pow((encoded + 0.055f) / 1.055f, 2.4f);
    }

    /// What a blend in display values draws of a glow `glow`, linear and at most one, at a coverage of
    /// `alpha` over black, as a share of what a blend in linear light draws: `decode(alpha encode(glow))`
    /// over `alpha glow`. **`objects.frag` adds a see-through surface's glow to its colour and blends the
    /// two in display values**, where the curve lifts nothing, and a trace blends in linear light: a glow
    /// texel of 145 at an alpha of two levels draws 1.1 levels over black there, and 7.3 here.
    ///
    /// **One where the blend is all there**, which a round trip through the curve would only nearly give.
    /// Where `alpha glow` is nought, the share's limit: one where the glow is in the curve's straight foot,
    /// which nought is, and `encode(glow) / 12.92 glow` for a glow at no coverage.
    RTX_SHADER float displayBlendShare(float glow, float alpha)
    {
        if (!(alpha < 1.0f))
            return 1.0f;

        const float bounded = min(glow, 1.0f);
        const float linear = alpha * bounded;
        if (linear > 0.0f)
            return decodeSrgb(alpha * encodeSrgb(bounded)) / linear;

        return bounded > 0.0f ? encodeSrgb(bounded) / (12.92f * bounded) : 1.0f;
    }

    /// `[Video] gamma` over a display-encoded value in [0, 1]: the value to the power of
    /// `inverseGamma`, one over the setting, so a gamma over one lifts the darks and leaves black
    /// and white where they are. The curve upstream's hardware ramp applied at scan-out, which SDL3
    /// no longer offers.
    ///
    /// **A gamma of one is the value without the power**, for the reason `contrastScale` gives: a
    /// device evaluates the power to a bound and not exactly, and a byte on a rounding edge would
    /// move in a picture nobody asked to change.
    RTX_SHADER float displayGamma(float encoded, float inverseGamma)
    {
        if (inverseGamma == 1.0f)
            return encoded;

        return pow(encoded, inverseGamma);
    }

    /// A linear colour as luma and two chroma differences, `(Y, Co, Cg)`: `Y = (R + 2G + B) / 4`,
    /// `Co = (R - B) / 2`, `Cg = (2G - R - B) / 4`. **The space a history is clamped in**, as
    /// ReLAX's is (`RELAX_HistoryClamping`): a box over its three axes holds a colour's brightness
    /// apart from its hue, where RGB's three would let a change of hue through at one brightness.
    /// Every coefficient a power of two, so the transform and `rgbOfYcocg` are exact inverses up to
    /// a float's rounding of the sums.
    RTX_SHADER vec3 ycocgOf(vec3 rgb)
    {
        return vec3(0.25f * rgb[0] + 0.5f * rgb[1] + 0.25f * rgb[2], 0.5f * rgb[0] - 0.5f * rgb[2],
            0.5f * rgb[1] - 0.25f * rgb[0] - 0.25f * rgb[2]);
    }

    /// The colour `ycocgOf` gave `ycocg` for.
    RTX_SHADER vec3 rgbOfYcocg(vec3 ycocg)
    {
        return vec3(ycocg[0] + ycocg[1] - ycocg[2], ycocg[0] + ycocg[2], ycocg[0] - ycocg[1] - ycocg[2]);
    }

    /// How much `toneMap` takes off a colour whose darkest channel is `darkest`: the shadow offset,
    /// ramped in over the first three times it, for the reason `toneMap` gives.
    RTX_SHADER float toneShadowOf(float darkest)
    {
        return TONE_SHADOW_OFFSET * clamp(darkest / (3.0f * TONE_SHADOW_OFFSET), 0.0f, 1.0f);
    }

    /// Where `toneMap` brings a colour whose brightest channel is `peak`, at or past
    /// `TONE_COMPRESSION_START`: a hyperbola through the compression point, asymptotic to one, so
    /// the whole range above it is brought inside the display's without ever reaching the end of it.
    RTX_SHADER float toneBrought(float peak)
    {
        const float span = 1.0f - TONE_COMPRESSION_START;
        return 1.0f - span * span / (peak + span - TONE_COMPRESSION_START);
    }

    /// `toneMap` of a grey at `level`, whose channels it moves alike and does not desaturate: the
    /// offset ramped off, then the compression past its start.
    RTX_SHADER float toneMapGrey(float level)
    {
        const float lifted = level - toneShadowOf(level);
        return lifted < TONE_COMPRESSION_START ? lifted : toneBrought(lifted);
    }

#ifdef RTX_HOST
}
#endif

// What both shading languages read and the host does not, for the reason `RTX_SHADER` gives.
#ifndef RTX_HOST

/// The largest of a colour's three channels.
///
/// **Not the luminance above**: a luminance asks how bright something looks and weighs the channels
/// by the eye; this asks how much of a colour there is at all, which is what a threshold wants.
RTX_SHADER float brightest(vec3 colour)
{
    return max(colour.x, max(colour.y, colour.z));
}

/// A colour spread about mid grey by `contrast` and carried toward its luminance by `saturation`:
/// `contrastScale`, then `saturatedChannel` in each channel.
///
/// One luminance for both, because the spread scales every channel alike and so scales the
/// luminance by the same number.
RTX_SHADER vec3 graded(vec3 colour, float contrast, float saturation)
{
    const float luminance = dot(colour, LUMINANCE_WEIGHTS);
    const float scale = contrastScale(luminance, contrast);
    const vec3 spread = colour * scale;
    const float spreadLuminance = luminance * scale;

    return vec3(saturatedChannel(spread.x, spreadLuminance, saturation),
        saturatedChannel(spread.y, spreadLuminance, saturation),
        saturatedChannel(spread.z, spreadLuminance, saturation));
}

/// Radiance to a display range: Khronos PBR Neutral, with its shadow offset ramped.
///
/// **Chosen for what it does to a flame.** It desaturates toward white as it compresses, so a torch
/// goes white the way a photograph of one does, rather than clipping channel by channel through
/// yellow and orange. Below `TONE_COMPRESSION_START` it is the identity.
///
/// **The shadow offset is ramped rather than taken whole, a departure from the published curve.**
/// Khronos takes a flat 0.04 off every channel, and for the darkest channel below 0.08 takes
/// `x - 6.25x^2` instead, which doubles the contrast through the whole bottom of the range and
/// inflates a night colour's blue-to-red ratio several times. The offset exists to cancel a
/// dielectric's four per cent Fresnel floor so a glTF `baseColor` reproduces under white light, a
/// guarantee that does not apply here; removing it outright loses real shadow contrast by day.
/// Ramping the amount away with the colour keeps that: black stays black, and above three times the
/// offset this is the published curve bit for bit.
RTX_SHADER vec3 toneMap(vec3 colour)
{
    colour -= toneShadowOf(min(colour.x, min(colour.y, colour.z)));

    const float peak = max(colour.x, max(colour.y, colour.z));
    if (peak < TONE_COMPRESSION_START)
        return colour;

    const float brought = toneBrought(peak);
    colour *= brought / peak;

    const float toward = 1.0 - 1.0 / (TONE_DESATURATION * (peak - brought) + 1.0);
    return mix(colour, vec3(brought), toward);
}

RTX_SHADER vec3 encodeSrgb(vec3 linear)
{
    return clamp(vec3(encodeSrgb(linear.x), encodeSrgb(linear.y), encodeSrgb(linear.z)), vec3(0.0), vec3(1.0));
}

RTX_SHADER vec3 decodeSrgb(vec3 encoded)
{
    return vec3(decodeSrgb(encoded.x), decodeSrgb(encoded.y), decodeSrgb(encoded.z));
}

RTX_SHADER vec3 displayBlendShare(vec3 glow, float alpha)
{
    return vec3(displayBlendShare(glow.x, alpha), displayBlendShare(glow.y, alpha), displayBlendShare(glow.z, alpha));
}

RTX_SHADER vec3 displayGamma(vec3 encoded, float inverseGamma)
{
    return vec3(displayGamma(encoded.x, inverseGamma), displayGamma(encoded.y, inverseGamma),
        displayGamma(encoded.z, inverseGamma));
}
// 1:1 exact artistic intent up to knee (0.80), smooth highlight shoulder & gradual white roll-off to peakNits
RTX_SHADER vec3 toneMapHdr(vec3 colour, float paperWhiteNits, float peakNits)
{
    const float paperWhite = paperWhiteNits / 80.0;
    const float peakRatio = peakNits / paperWhiteNits;

    // Rec.709 -> ACEScg (AP1) approximation for natural filmic crosstalk
    const mat3 rec709ToAp1
        = mat3(0.613097, 0.070194, 0.020616, 0.339523, 0.916354, 0.109570, 0.047379, 0.013452, 0.869815);
    const mat3 ap1ToRec709
        = mat3(1.705051, -0.130256, -0.024003, -0.621792, 1.140805, -0.128969, -0.083259, -0.010548, 1.152972);

    vec3 ap1 = max(rec709ToAp1 * colour, vec3(0.0));

    const float peak = max(ap1.x, max(ap1.y, ap1.z));
    if (peak <= 0.0)
        return vec3(0.0);

    // Gentle highlight knee at 0.80 for seamless transition into peak HDR luminance
    const float knee = 0.80;
    if (peak > knee)
    {
        const float headroom = max(peakRatio - knee, 0.001);
        const float over = peak - knee;
        const float mappedPeak = knee + headroom * (over / (over + headroom));
        ap1 *= mappedPeak / peak;

        // Khronos-calibrated highlight desaturation (0.12) preserves rich fire/magic hues while letting extreme cores
        // approach peakNits
        const float desat = 1.0 - 1.0 / (0.12 * over + 1.0);
        ap1 = mix(ap1, vec3(mappedPeak), desat);
    }

    return max(ap1ToRec709 * ap1, vec3(0.0)) * paperWhite;
}

#endif

#endif
