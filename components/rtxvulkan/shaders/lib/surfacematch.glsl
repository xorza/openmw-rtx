#ifndef OPENMW_COMPONENTS_RTXVULKAN_SHADERS_LIB_SURFACEMATCH_GLSL
#define OPENMW_COMPONENTS_RTXVULKAN_SHADERS_LIB_SURFACEMATCH_GLSL

// Whether two samples of the frame are one surface: the rule every denoising pass asks by, over time (a
// history's texel against this frame's pixel) and across the screen (a tap against its centre).
//
// **One rule, so two filters cannot disagree about where a surface ends.** The accumulator, the wavelet and
// the shadow denoiser each reject what is not the surface in front of them; written three times, a shadow
// would stop at an edge the bounce under it blurs across.

#include "shared/accumulate.h"
#include "shared/fields.h"
#include "camera.h"
#include "gbuffer.h"
#include "look.h"

#include "pixels.glsl"

/// Where a pixel's surface stood on the previous frame's screen, as the four texels a bilinear fetch
/// of it spans: the lower corner, and how far across the four it lies.
struct HistoryFootprint
{
    ivec2 mLow;
    vec2 mAcross;
};

/// **At the pixel's centre and not at where the ray went**: a history texel holds a mean over many frames'
/// samples, each through `i + 0.5 + jitter`, whose centre is `i + 0.5`, so it is fetched at
/// `at + 0.5 + motion`, as NRD fetches its own.
///
/// @param moved the pixel's `CHANNEL_MOTION`.
HistoryFootprint historyFootprint(ivec2 at, vec3 moved)
{
    const vec2 before = vec2(at) + 0.5 + moved.xy;
    const vec2 corner = before - 0.5;
    return HistoryFootprint(ivec2(floor(corner)), fract(corner));
}

/// The `corner`th of the four texels, nought to three: x in the low bit, y in the high one.
ivec2 historyTap(HistoryFootprint footprint, int corner)
{
    return footprint.mLow + ivec2(corner & 1, corner >> 1);
}

/// What the `corner`th texel weighs in the bilinear fetch.
///
/// **Arithmetic on the counter rather than a table read at it** — `atrous.comp`'s `kernelAt` says why a
/// fixed table is not one here.
float historyShare(HistoryFootprint footprint, int corner)
{
    const vec2 share = mix(vec2(1.0) - footprint.mAcross, footprint.mAcross, vec2(ivec2(corner & 1, corner >> 1)));
    return share.x * share.y;
}

/// Where the trace's ray through `pixel` ended up, `away` along it, through `eye`.
///
/// **The trace's own `rayAt` through the eye the trace used, so these are the rays that were actually
/// shaded.** The eye's place drops out because every use of this is a difference between two of them, which
/// is why `Camera` does not carry one.
vec3 positionAlong(Camera eye, ivec2 pixel, float away)
{
    const Ray ray = rayAt(eye, vec2(pixel));
    return ray.mOffset + ray.mDirection * away;
}

/// What one pixel covers `away` along `eye`'s rays: the scale every plane offset is measured against. Never
/// nought, or a surface at the eye would reject every neighbour.
///
/// **A parallel projection's is a constant**, one pixel of the box wide for the whole of the ray, which is
/// the same figure the trace picks its mip level with.
float footprintAlong(Camera eye, float away)
{
    const Cone cone = coneAt(eye);
    return max(cone.mWidth + cone.mSpread * away, 1e-4);
}

/// A pixel's surface as the history is held to it: where the previous frame's eye saw it, and how
/// far off its plane a texel may stand and still be it. Made once a pixel by `historyPlane`, and
/// every texel any temporal filter takes is held to it by `heldSurfaceMatches`.
struct HistoryPlane
{
    /// The eyes the history's texels were traced through (`previousEye`), the world's and the arms' as
    /// `eyeOfPixel` takes them: the previous basis, the arms' at their spread, and the previous jitter, since a
    /// held surface is one frame's geometry (`historyFootprint`).
    Eyes mBefore;

    vec3 mNormal;

    /// The pixel's point from the eye that saw it before, which no history texel is held to without.
    vec3 mAnchor;

    /// In world units: `planeTolerance`, and below nought where there was no previous eye, which
    /// refuses every texel.
    float mTolerance;
};

/// How far off a pixel's plane a history texel may stand and still be its surface, in world units: ReLAX's
/// `disocclusionThreshold * frustumSize / lerp(0.05, 1, NoV)`, with `ACCUMULATE_PLANE` its threshold and
/// NoV the cosine between the surface and the ray that found it.
///
/// **Looser at a grazing angle, as ReLAX is**: there a step across the surface moves the point far along
/// the ray, and what the motion and the stored distance round by moves it off the plane by as much.
float planeTolerance(Camera eye, float away, vec3 normal, vec3 direction)
{
    const float side = footprintAlong(eye, away) * float(min(eye.mWidth, eye.mHeight));
    return ACCUMULATE_PLANE * side / mix(0.05, 1.0, abs(dot(normal, direction)));
}

/// The previous frame's eye of a pixel `onArms` (`surfaceOnArms`): the arms' plane over the
/// previous basis, as `previousScreenThrough` reads it, or the world's.
Camera previousEye(HistoryConstants history, bool onArms)
{
    Camera eye = onArms ? history.mEyes.mArms : history.mEyes.mWorld;
    const vec2 spread = onArms ? history.mArmsSpread : vec2(1.0);
    eye.mBasis = history.mPrevious;
    eye.mBasis.mRight *= spread.x;
    eye.mBasis.mUp *= spread.y;
    eye.mJitter = history.mPreviousJitter;
    return eye;
}

/// The plane of the surface at `at` whose `CHANNEL_SURFACE`, or `CHANNEL_PANE_SURFACE`, reads `seen`.
///
/// **Its point from the eye the history was measured from.** `CHANNEL_MOTION` says where it stood on the
/// previous screen and how much farther from that eye, so it is rebuilt there and not at this frame's
/// distance: from this frame's eye, an eye walking toward a surface found each frame's history a step off the
/// plane and the filter showed one frame's noise. **The ray goes through the previous basis at this frame's
/// jitter**, since the motion is measured from the jittered point this frame's ray was aimed at
/// (`reprojected`).
///
/// @param moved the pixel's `CHANNEL_MOTION`.
HistoryPlane historyPlane(HistoryConstants history, ivec2 at, vec2 seen, vec3 moved)
{
    const vec3 normal = unpackSurfaceNormal(seen.x);
    const float away = surfaceDistance(seen.y);
    const Camera eye = eyeOfPixel(seen.y, history.mEyes);
    const Camera before = previousEye(history, surfaceOnArms(seen.y));
    Camera landed = before;
    landed.mJitter = eye.mJitter;
    const Ray ray = rayAt(landed, vec2(at) + moved.xy);
    const vec3 anchor = ray.mOffset + ray.mDirection * (away + moved.z);
    const bool seenBefore = dot(history.mPrevious.mForward, history.mPrevious.mForward) > 0.0;
    const float tolerance = planeTolerance(eye, away, normal, rayAt(eye, vec2(at)).mDirection);
    return HistoryPlane(Eyes(previousEye(history, false), previousEye(history, true)), normal, anchor,
        seenBefore ? tolerance : -1.0);
}

/// Whether the history texel at `tap`, whose surface the frame before's `CHANNEL_SURFACE` or
/// `CHANNEL_PANE_SURFACE` reads `was` (`GBuffer::getHeld`), is the surface `plane` stands for: its normal
/// within `ACCUMULATE_FACING` of the plane's, and the point it holds, rebuilt along the ray of the eye that
/// saw it — the arms' or the world's, which its distance's sign says — within the plane's tolerance of it.
bool heldSurfaceMatches(vec2 was, ivec2 tap, HistoryPlane plane)
{
    if (was.x == SURFACE_NO_NORMAL)
        return false;

    const Camera eye = eyeOfPixel(was.y, plane.mBefore);
    const vec3 there = positionAlong(eye, tap, surfaceDistance(was.y));
    return dot(unpackSurfaceNormal(was.x), plane.mNormal) >= ACCUMULATE_FACING
        && abs(dot(plane.mNormal, there - plane.mAnchor)) <= plane.mTolerance;
}

/// Which of the frame before's texels a temporal filter reads for a pixel's history: each tap where that
/// frame kept it (`mHeldSwap`), or, for a pixel whose field follows one water path of two (`splitIn`), in
/// its own field's half (`storedInField`), which held the same path — Quake II RTX's temporal pass, which
/// keeps a checkerboarded pixel to its field.
struct HistoryFields
{
    uint mHeldSwap;
    bool mInField;
    uint mField;
};

/// @param motion the pixel's `CHANNEL_MOTION`, whose fourth says whether it splits.
HistoryFields historyFieldsOf(ivec2 pixel, vec4 motion, uint frameNumber, uint previousFrame)
{
    return HistoryFields(fieldSwapOf(previousFrame), splitIn(motion), fieldOf(uvec2(pixel), fieldSwapOf(frameNumber)));
}

/// What a filter with no split pixels reads: every tap where the frame before kept it.
HistoryFields acrossFields(uint previousFrame)
{
    return HistoryFields(fieldSwapOf(previousFrame), false, 0u);
}

/// Where the frame before stored what a filter reads for the tap `historyAt` (`HistoryFields`). A tap
/// off the frame's edge has no place, and is tested with `outsideOf` first.
ivec2 heldStoredAt(ivec2 historyAt, uint width, HistoryFields fields)
{
    return fields.mInField ? ivec2(storedInField(uvec2(historyAt), fields.mField, width))
                           : storedAt(historyAt, width, fields.mHeldSwap);
}

/// The pixel of the frame before whose texel `heldStoredAt` read: the tap itself across the fields,
/// and in a field, the tap or its neighbour along the row. **Past the frame's width at the slot an
/// odd width leaves empty**, which `outsideOf` refuses.
ivec2 heldPixelAt(ivec2 stored, uint width, HistoryFields fields)
{
    return ivec2(pixelOf(uvec2(stored), fields.mHeldSwap, width));
}

/// Which of the four texels `footprint` spans are the surface of `plane`, into a new `uint` named `matched`, a
/// bit a corner (`historyTap`): each that weighs in the bilinear fetch, stands on the screen, both where the
/// frame before stored it and as the pixel that texel holds, and whose surface matches (`heldSurfaceMatches`
/// against `heldImage`, the frame before's surface channel, at the texel `fields` reads).
///
/// **One match for every temporal filter** (the accumulator's, which the shadow denoiser reads as
/// `ACCUMULATE_MATCH`, the glossy filter's and the pane filter's), so they cannot come to refuse a tap by three
/// rules.
///
/// **The match first and the history after, in a loop of its own over the matched taps**
/// (`RTX_HISTORY_GATHER`): the plane and its two eyes are then dead before a filter's sums are live, where one
/// loop held both, a tier of registers on AMD's drivers for the accumulator and the glossy filter
/// (`.notes/research/2026-12-01-history-gathers.md`).
#define RTX_HISTORY_MATCH(matched, footprint, extent, fields, heldImage, plane)                    \
    uint matched = 0u;                                                                             \
    for (int historyCorner = 0; historyCorner < 4; ++historyCorner)                                \
    {                                                                                              \
        const ivec2 historyAt = historyTap(footprint, historyCorner);                              \
        const ivec2 historyStored = heldStoredAt(historyAt, (extent).x, fields);                   \
        const ivec2 historyPixel = heldPixelAt(historyStored, (extent).x, fields);                 \
        if (historyShare(footprint, historyCorner) <= 0.0 || outsideOf(historyAt, extent)          \
            || outsideOf(historyPixel, extent)                                                     \
            || !heldSurfaceMatches(imageLoad(heldImage, historyStored).rg, historyPixel, plane))   \
            continue;                                                                              \
        matched |= 1u << uint(historyCorner);                                                      \
    }

/// Whether `matched` holds the `corner`th texel of its footprint (`RTX_HISTORY_MATCH`).
bool historyMatched(uint matched, int corner)
{
    return ((matched >> uint(corner)) & 1u) != 0u;
}

/// A history fetch over the texels of `footprint` that `matched` marks, summing into the caller's own sums
/// and into a new `float` named `weight` the shares of the taps it took: for each, `load`, a statement that
/// reads the tap's history where it is stored, `historyStored`; then, where `holds` (an expression over what
/// `load` read, `true` for a filter that keeps every matched tap), `sum`, the statements that add it by its
/// bilinear share, `historyBilinear`.
///
/// **One gather for every temporal filter** (the accumulator, the shadow denoiser, the glossy and the pane
/// filters), so no kernel weighs a tap itself and none can come to lose its test of what it holds
/// (`RtxSourceRulesTest`). **And each tap's history loaded once**: tested as the taps were matched, it was
/// loaded again to be summed, and no driver merged the two.
#define RTX_HISTORY_GATHER(weight, footprint, extent, fields, matched, load, holds, sum)           \
    float weight = 0.0;                                                                            \
    for (int historyCorner = 0; historyCorner < 4; ++historyCorner)                                \
    {                                                                                              \
        if (!historyMatched(matched, historyCorner))                                               \
            continue;                                                                              \
        const ivec2 historyStored                                                                  \
            = heldStoredAt(historyTap(footprint, historyCorner), (extent).x, fields);              \
        load;                                                                                      \
        if (!(holds))                                                                              \
            continue;                                                                              \
        const float historyBilinear = historyShare(footprint, historyCorner);                      \
        sum;                                                                                       \
        weight += historyBilinear;                                                                 \
    }

/// How nearly a tap faces the way the centre's surface does, as a weight: SVGF's normal test, the cosine to
/// a power — the hundred and twenty-eighth for the wavelet's levels, the shadow's and the clamp's, the
/// eighth for the history fix.
///
/// **Clamped above as well as below.** A unit vector normalised in floats has a length just off one, so a dot
/// with a normal that matches (the centre tap's with its own, above all) can pass one, and a hundred and
/// twenty-eight powers of that is a weight too heavy.
///
/// **By squaring, and not by `pow`**, which the pin leaves to the device (`spirvpin.hpp`), where a product is
/// rounded exactly by the specification.
struct FacingWeights
{
    /// The history fix's, the eighth: NRD's `historyFixEdgeStoppingNormalPower`.
    float mFix;

    /// The wavelet's, the shadow filter's and the clamp's, the hundred and twenty-eighth: it keeps a
    /// tap at more than about six degrees of tilt from contributing anything, which is what stops a
    /// wall bleeding into the floor it meets. SVGF's own.
    float mFilter;
};

FacingWeights facingWeights(vec3 normal, vec3 there)
{
    const float cosine = clamp(dot(normal, there), 0.0, 1.0);
    const float second = cosine * cosine;
    const float fourth = second * second;
    const float eighth = fourth * fourth;
    const float sixteenth = eighth * eighth;
    const float thirtySecond = sixteenth * sixteenth;
    const float sixtyFourth = thirtySecond * thirtySecond;
    return FacingWeights(eighth, sixtyFourth * sixtyFourth);
}

/// How far a tap lies off the plane of the centre's surface, as a weight: one in the plane, and falling by
/// `e` for every `ATROUS_PLANE_SIGMA` pixel footprints out of it.
///
/// **A plane-distance test and not SVGF's depth gradient**, which is what the denoisers written since —
/// NRD's among them — settled on, and which handles a grazing floor without a derivative a ray tracer has
/// no rasterizer to hand it.
float coplanarWeight(vec3 normal, vec3 position, vec3 there, float footprint)
{
    const float offset = abs(dot(normal, there - position));
    return exp(-offset / (ATROUS_PLANE_SIGMA * footprint));
}

#endif
