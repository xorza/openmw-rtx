#ifndef OPENMW_COMPONENTS_RTX_SHADERS_COLOUR_H
#define OPENMW_COMPONENTS_RTX_SHADERS_COLOUR_H

#include "hosttypes.h"
#include "look.h"
#include "portable.h"

#ifdef RTX_HOST
namespace Rtx::Shaders {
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
RTX_SHADER float saturatedChannel(float channel, float luminance, float saturation) {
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
RTX_SHADER float contrastScale(float luminance, float contrast) {
    const float smallestNormal = 1.17549435e-38f;
    if (contrast == 1.0f || !(luminance >= smallestNormal)) {
        return 1.0f;
    }

    return exp2((contrast - 1.0f) * log2(luminance / EXPOSURE_KEY));
}

/// The sRGB transfer curve, linear radiance to what a display expects of a byte. The piecewise
/// form and not the 2.2 approximation, which differs by several per cent in the darks.
///
/// **Per component, and a ternary rather than a vector select.** GLSL picks a side with `mix`
/// over a `bvec3`, which the host has no spelling for. A select with a boolean weight picks a
/// side rather than blending toward one. The host's `Rtx::toEncoded` is this, clamped.
RTX_SHADER float encodeSrgb(float linear) {
    if (linear <= 0.0031308f) {
        return linear * 12.92f;
    }

    return 1.055f * pow(max(linear, 0.0f), 1.0f / 2.4f) - 0.055f;
}

/// The curve the other way: a stored value back to the linear radiance it stands for, which is
/// what a sampler does to a display-encoded texel and what a dispatch reading the bytes through
/// a `UNORM` view has to do itself. The host's `Rtx::toLinear` is this, off a table for bytes.
RTX_SHADER float decodeSrgb(float encoded) {
    if (encoded <= 0.04045f) {
        return encoded / 12.92f;
    }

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
RTX_SHADER float displayBlendShare(float glow, float alpha) {
    if (!(alpha < 1.0f)) {
        return 1.0f;
    }

    const float bounded = min(glow, 1.0f);
    const float linear = alpha * bounded;
    if (linear > 0.0f) {
        return decodeSrgb(alpha * encodeSrgb(bounded)) / linear;
    }

    return bounded > 0.0f ? encodeSrgb(bounded) / (12.92f * bounded) : 1.0f;
}

/// `[Video] gamma` over a display-encoded value: the value to the power of `inverseGamma`, one over the
/// setting, so a gamma over one lifts the darks and leaves black and white where they are. What stands
/// over white, which an HDR picture alone holds, keeps its distance from it: a power would move the
/// display's peak with the player's darks. The curve upstream's hardware ramp applied at scan-out, which SDL3
/// no longer offers.
///
/// **A gamma of one is the value without the power**, for the reason `contrastScale` gives: a
/// device evaluates the power to a bound and not exactly, and a byte on a rounding edge would
/// move in a picture nobody asked to change.
RTX_SHADER float displayGamma(float encoded, float inverseGamma) {
    if (inverseGamma == 1.0f) {
        return encoded;
    }

    return pow(min(encoded, 1.0f), inverseGamma) + max(encoded - 1.0f, 0.0f);
}

/// A linear colour as luma and two chroma differences, `(Y, Co, Cg)`: `Y = (R + 2G + B) / 4`,
/// `Co = (R - B) / 2`, `Cg = (2G - R - B) / 4`. **The space a history is clamped in**, as
/// ReLAX's is (`RELAX_HistoryClamping`): a box over its three axes holds a colour's brightness
/// apart from its hue, where RGB's three would let a change of hue through at one brightness.
/// Every coefficient a power of two, so the transform and `rgbOfYcocg` are exact inverses up to
/// a float's rounding of the sums.
RTX_SHADER vec3 ycocgOf(vec3 rgb) {
    return vec3(
        0.25f * rgb[0] + 0.5f * rgb[1] + 0.25f * rgb[2], 0.5f * rgb[0] - 0.5f * rgb[2],
        0.5f * rgb[1] - 0.25f * rgb[0] - 0.25f * rgb[2]
    );
}

/// The colour `ycocgOf` gave `ycocg` for.
RTX_SHADER vec3 rgbOfYcocg(vec3 ycocg) {
    return vec3(ycocg[0] + ycocg[1] - ycocg[2], ycocg[0] + ycocg[2], ycocg[0] - ycocg[1] - ycocg[2]);
}

/// How much `toneMap` takes off a colour whose darkest channel is `darkest`: the shadow offset,
/// ramped in over the first three times it, for the reason `toneMap` gives.
RTX_SHADER float toneShadowOf(float darkest) {
    return TONE_SHADOW_OFFSET * clamp(darkest / (3.0f * TONE_SHADOW_OFFSET), 0.0f, 1.0f);
}

/// Where `toneMap` brings a colour whose brightest channel is `peak`, at or past
/// `TONE_COMPRESSION_START`: a hyperbola through the compression point, asymptotic to `headroom`, so
/// the whole range above it is brought inside the display's without ever reaching the end of it.
///
/// @param headroom the brightest the display shows over white: one in SDR.
RTX_SHADER float toneBrought(float peak, float headroom) {
    // The headroom over one apart, so that at one the span is the constant's own rounding.
    const float span = (headroom - 1.0f) + (1.0f - TONE_COMPRESSION_START);
    return headroom - span * span / (peak + span - TONE_COMPRESSION_START);
}

/// The headroom that takes a colour `toneBrought` brought under `headroom`, over one, the rest of the way to
/// where it stands in SDR: `toneBrought(toneBrought(p, headroom), sdrHeadroomOf(headroom))` is
/// `toneBrought(p, 1)`.
///
/// **Exact, because the curves compose.** With `x` past the compression's start and `s` the span,
/// `toneBrought` is `s x / (s + x)`, whose reciprocal is `1/s + 1/x`: one curve after another adds the
/// reciprocals of their spans, and this span's is SDR's less the display's.
RTX_SHADER float sdrHeadroomOf(float headroom) {
    return TONE_COMPRESSION_START
        + (1.0f - TONE_COMPRESSION_START) * (headroom - TONE_COMPRESSION_START) / (headroom - 1.0f);
}

/// `toneMap` of a grey at `level`, whose channels it moves alike and does not desaturate: the
/// offset ramped off, then the compression past its start.
RTX_SHADER float toneMapGrey(float level, float headroom) {
    const float lifted = level - toneShadowOf(level);
    return lifted < TONE_COMPRESSION_START ? lifted : toneBrought(lifted, headroom);
}

/// The most the PQ curve can say, in nits (SMPTE ST 2084).
const float PQ_PEAK_NITS = 10000.0f;

/// The PQ curve of SMPTE ST 2084, light as a share of `PQ_PEAK_NITS` to what an HDR10 image holds.
RTX_SHADER float encodePq(float share) {
    // The standard's own fractions, each of which a float holds exactly.
    const float m1 = 0.1593017578125f; // 2610 / 16384
    const float m2 = 78.84375f; // 2523 / 4096 * 128
    const float c1 = 0.8359375f; // 3424 / 4096
    const float c2 = 18.8515625f; // 2413 / 4096 * 32
    const float c3 = 18.6875f; // 2392 / 4096 * 32

    const float raised = pow(max(share, 0.0f), m1);
    return pow((c1 + c2 * raised) / (1.0f + c3 * raised), m2);
}

/// The inverse PQ curve of SMPTE ST 2084: what an HDR10 image holds back to light as a share
/// of `PQ_PEAK_NITS`.
RTX_SHADER float decodePq(float encoded) {
    const float m1 = 0.1593017578125f;
    const float m2 = 78.84375f;
    const float c1 = 0.8359375f;
    const float c2 = 18.8515625f;
    const float c3 = 18.6875f;

    const float p = pow(max(encoded, 0.0f), 1.0f / m2);
    return pow(max(p - c1, 0.0f) / max(c2 - c3 * p, 1.0e-6f), 1.0f / m1);
}

/// Each of Rec. 709's primaries as a weight of Rec. 2020's three (inverse of `rec2020Of`).
const vec3 REC709_RED = vec3(1.6604910f, -0.5876411f, -0.0728499f);
const vec3 REC709_GREEN = vec3(-0.1245505f, 1.1328999f, -0.0083494f);
const vec3 REC709_BLUE = vec3(-0.0181508f, -0.1005789f, 1.1187297f);

RTX_SHADER vec3 rec709Of(vec3 rgb2020) {
    return vec3(
        REC709_RED[0] * rgb2020[0] + REC709_RED[1] * rgb2020[1] + REC709_RED[2] * rgb2020[2],
        REC709_GREEN[0] * rgb2020[0] + REC709_GREEN[1] * rgb2020[1] + REC709_GREEN[2] * rgb2020[2],
        REC709_BLUE[0] * rgb2020[0] + REC709_BLUE[1] * rgb2020[1] + REC709_BLUE[2] * rgb2020[2]
    );
}

/// Each of Rec. 2020's primaries as a weight of Rec. 709's three, which these colours are in: the two
/// spaces' matrices to XYZ, one the inverse of the other's (`RtxRec2020Test` derives them from the
/// primaries). A row sums to one, so a grey stays the grey it was.
const vec3 REC2020_RED = vec3(0.6274039f, 0.3292830f, 0.0433131f);
const vec3 REC2020_GREEN = vec3(0.0690973f, 0.9195404f, 0.0113623f);
const vec3 REC2020_BLUE = vec3(0.0163914f, 0.0880133f, 0.8955953f);

RTX_SHADER vec3 rec2020Of(vec3 rgb) {
    return vec3(
        REC2020_RED[0] * rgb[0] + REC2020_RED[1] * rgb[1] + REC2020_RED[2] * rgb[2],
        REC2020_GREEN[0] * rgb[0] + REC2020_GREEN[1] * rgb[1] + REC2020_GREEN[2] * rgb[2],
        REC2020_BLUE[0] * rgb[0] + REC2020_BLUE[1] * rgb[1] + REC2020_BLUE[2] * rgb[2]
    );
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
RTX_SHADER float brightest(vec3 colour) {
    return max(colour.x, max(colour.y, colour.z));
}

/// A colour spread about mid grey by `contrast` and carried toward its luminance by `saturation`:
/// `contrastScale`, then `saturatedChannel` in each channel.
///
/// One luminance for both, because the spread scales every channel alike and so scales the
/// luminance by the same number.
RTX_SHADER vec3 graded(vec3 colour, float contrast, float saturation) {
    const float luminance = dot(colour, LUMINANCE_WEIGHTS);
    const float scale = contrastScale(luminance, contrast);
    const vec3 spread = colour * scale;
    const float spreadLuminance = luminance * scale;

    return vec3(
        saturatedChannel(spread.x, spreadLuminance, saturation),
        saturatedChannel(spread.y, spreadLuminance, saturation), saturatedChannel(spread.z, spreadLuminance, saturation)
    );
}

/// The part of `toneMap` past `TONE_COMPRESSION_START`: the brightest channel brought under `headroom`, and
/// the colour carried toward white by how far that moved it.
RTX_SHADER vec3 toneCompressed(vec3 colour, float headroom) {
    const float peak = max(colour.x, max(colour.y, colour.z));
    if (peak < TONE_COMPRESSION_START) {
        return colour;
    }

    const float brought = toneBrought(peak, headroom);
    colour *= brought / peak;

    const float toward = 1.0 - 1.0 / (TONE_DESATURATION * (peak - brought) + 1.0);
    return mix(colour, vec3(brought), toward);
}

/// Radiance to a display range: Khronos PBR Neutral, with its shadow offset ramped and its end at
/// `headroom`, the brightest the display shows over white, where Khronos's is white itself.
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
RTX_SHADER vec3 toneMap(vec3 colour, float headroom) {
    return toneCompressed(colour - toneShadowOf(min(colour.x, min(colour.y, colour.z))), headroom);
}

RTX_SHADER vec3 encodeSrgb(vec3 linear) {
    return clamp(vec3(encodeSrgb(linear.x), encodeSrgb(linear.y), encodeSrgb(linear.z)), vec3(0.0), vec3(1.0));
}

/// The curve carried on past white, for a picture whose store can hold what stands over it.
RTX_SHADER vec3 encodeSrgbOverWhite(vec3 linear) {
    return vec3(encodeSrgb(linear.x), encodeSrgb(linear.y), encodeSrgb(linear.z));
}

RTX_SHADER vec3 encodePq(vec3 share) {
    return vec3(encodePq(share.x), encodePq(share.y), encodePq(share.z));
}

RTX_SHADER vec3 decodePq(vec3 encoded) {
    return vec3(decodePq(encoded.x), decodePq(encoded.y), decodePq(encoded.z));
}

/// Per-channel PQ shadow toe (matching Lilium's "RGB in PQ" black floor fix):
/// Lowers `floorPq` -> 0.0 and rejoins 1:1 PQ response at `kneePq` with C1 continuity.
/// `linear` is Rec. 709 linear light where 1.0 = `paperWhiteNits` (typically 203 nits).
RTX_SHADER vec3 applyShadowToePq(vec3 linear, float paperWhiteNits, float floorPq, float kneePq) {
    if (floorPq <= 0.0 || kneePq <= floorPq) {
        return linear;
    }

    const vec3 share2020
        = clamp(rec2020Of(max(linear, vec3(0.0))) * (paperWhiteNits / PQ_PEAK_NITS), vec3(0.0), vec3(1.0));
    const vec3 pq = encodePq(share2020);

    const float span = kneePq - floorPq;
    const vec3 t = clamp((pq - floorPq) / span, vec3(0.0), vec3(1.0));
    const vec3 t2 = t * t;
    const vec3 t3 = t2 * t;
    const vec3 curvePq = (-2.0 * t3 + 3.0 * t2) * kneePq + (t3 - t2) * span;

    const vec3 outPq = mix(curvePq, pq, greaterThanEqual(pq, vec3(kneePq)));
    const vec3 outLinear = rec709Of(decodePq(outPq)) * (PQ_PEAK_NITS / paperWhiteNits);
    return max(outLinear, vec3(0.0));
}

RTX_SHADER vec3 decodeSrgb(vec3 encoded) {
    return vec3(decodeSrgb(encoded.x), decodeSrgb(encoded.y), decodeSrgb(encoded.z));
}

RTX_SHADER vec3 displayBlendShare(vec3 glow, float alpha) {
    return vec3(displayBlendShare(glow.x, alpha), displayBlendShare(glow.y, alpha), displayBlendShare(glow.z, alpha));
}

RTX_SHADER vec3 displayGamma(vec3 encoded, float inverseGamma) {
    return vec3(
        displayGamma(encoded.x, inverseGamma), displayGamma(encoded.y, inverseGamma),
        displayGamma(encoded.z, inverseGamma)
    );
}

#endif

#endif
