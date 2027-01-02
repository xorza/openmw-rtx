#ifndef OPENMW_COMPONENTS_RTXVULKAN_SHADERS_TRACE_DENOISE_ATROUSLEVEL_GLSL
#define OPENMW_COMPONENTS_RTXVULKAN_SHADERS_TRACE_DENOISE_ATROUSLEVEL_GLSL

// One level of an edge-stopping à-trous wavelet, over the indirect channel and the share of it that is the
// fill.
//
// **The first level writes where the accumulator will look for its history**, which is SVGF's feedback:
// what a pixel carries into the next frame is the filtered light rather than the single sample that went
// into it.
//
// **It filters light and never a surface.** The trace divided the albedo out, so what is here varies slowly
// across a wall and a blur can average it without destroying anything; the composite multiplies the texture
// back in afterwards at full sharpness. Filtering a finished picture is what makes a denoiser look like a
// smear.
//
// **The other two edge-stopping functions are not SVGF's.** Its depth term divides by the depth gradient
// along the tap, `exp(-|z(p) - z(q)| / (sigma_z * |grad z . (p - q)| + eps))`; what is below is a
// plane-distance test, which the denoisers written since (NRD's among them) settled on and which handles a
// grazing floor without a derivative a ray tracer has no rasterizer to hand it.
//
// **The alpha holds the deviation, its square root, and not the variance itself.** Each level shrinks the
// variance by its weights' squares and stores it in a half (`ATROUS_CHANNEL`): in dim light it fell under the
// least normal half, 6.1e-5, or was flushed to nought, and the brightness test refused every tap in the dark.
// The deviation spans half the exponents, so a half holds it where it held none of the variance.
//
// **The first level is also NRD's history fix** (`ACCUMULATE_FIX_FRAMES`): at a pixel whose mean holds that
// few frames, its taps stand `ACCUMULATE_FIX_STRIDE / (1 + n)` apart under ReLAX's flat kernel, with no
// brightness test, so the pixel takes the light of the surface around it.
//
// **Only the first level is wide** (`ATROUS_WIDE`): a 5×5 B3 kernel over a 3×3 prefilter of the variance,
// and the history fix.

#include "shared/accumulate.h"
#include "shared/atrous.h"
#include "camera.h"
#include "colour.h"
#include "gbuffer.h"
#include "shared/sets.h"
#include "shared/shadow.h"

#include "lib/census.glsl"
#include "lib/halfround.glsl"
#include "lib/hash.glsl"
#include "lib/pixels.glsl"
#include "lib/sharedexponent.glsl"
#include "lib/surfacematch.glsl"

/// Whether this module is the first level, wide, or one of the narrow levels after it.
layout(constant_id = ATROUS_SPEC_WIDE) const bool ATROUS_WIDE = true;

/// Whether the fill stands apart from the bounce: false where no bounce is traced, whose fill is the
/// bounce whole, and whose fill images keep only their count.
layout(constant_id = ATROUS_SPEC_FILL) const bool ATROUS_HOLDS_FILL = true;

/// Whether the composing level writes the masks the frame's upscaler reads: FSR's does, and DLSS has no
/// input for them.
layout(constant_id = ATROUS_SPEC_UPSCALE_MASKS) const bool ATROUS_UPSCALE_MASKS = true;

layout(local_size_x = ATROUS_WORKGROUP, local_size_y = ATROUS_WORKGROUP) in;

/// Whether this level writes what a level after it, or the next frame's accumulator, reads: all but the
/// narrow level that composes the frame. The wide level holds the accumulator's feedback, composing or not.
#ifdef ATROUS_COMPOSE
const bool STORES_LEVEL = ATROUS_WIDE;
#else
const bool STORES_LEVEL = true;
#endif

/// The one bounce, albedo divided out, as the last level left it, and in `a` the deviation of its
/// luminance: the accumulator's clamp's for the first level, and what the last level's average left of it
/// for every level after.
///
/// **A sampled image and not a storage one, on every input this pass only reads**: the bindings
/// in `atrouspass.cpp` carry the measurement. A sampled declaration states no format, which is why these three name none.
layout(set = SET_PASS, binding = ATROUS_BIND_SOURCE) uniform texture2D source;

/// Where this level puts what it made of it, rounded to the half it holds: at random at the first
/// level, which writes the history, and to the nearest at every level after it (`atrous.h`).
layout(set = SET_PASS, binding = ATROUS_BIND_FILTERED) uniform writeonly image2D filtered;

/// The shading normal's code in `r` and the distance from the eye in `g`, in world units, with the eye the
/// ray left in its sign — `CHANNEL_SURFACE`, `packSurfaceDistance`.
layout(set = SET_PASS, binding = ATROUS_BIND_SURFACE) uniform texture2D surfaceChannel;

/// The share of `source` that is the fill, as the last level left it, and where this level puts what it
/// made of it.
///
/// **Taken by the weights the whole bounce's taps earn**, and by no luminance test of its own: a level is
/// linear in what it averages, so the fill's answer stays the share of the bounce's answer that it was
/// going in.
layout(set = SET_PASS, binding = ATROUS_BIND_FILL_SOURCE) uniform texture2D fillSource;
layout(set = SET_PASS, binding = ATROUS_BIND_FILL_FILTERED) uniform writeonly image2D fillFiltered;

/// The accumulator's fast means, as the clamp wrote them: where the history fix rebuilds a pixel, its
/// answer goes here too, so the next frame's fast mean starts from the rebuilt light and not from one raw
/// sample — ReLAX's clamp copies the fixed history into the slow one, so after it the two hold one light
/// (`RELAX_HistoryClamping`).
layout(set = SET_PASS, binding = ATROUS_BIND_FAST, ACCUMULATE_FAST) uniform writeonly uimage2D fast;

layout(push_constant, scalar) uniform Push
{
    AtrousConstants level;
};

#ifdef ATROUS_COMPOSE
// The composite's channels and the filters' answers, which the last level reads to compose the frame
// where the cascade ends, and the frame it composes over — `composite.comp`'s, at bindings of this
// module's own. No format on the light, for the reasons the composite gives.
layout(set = SET_PASS, binding = ATROUS_COMPOSE_BIND_DIRECT) uniform readonly image2D direct;
/// The frame in its own order, which the channels are not (`storedAt`), for everything after the
/// trace to read as a picture.
layout(set = SET_PASS, binding = ATROUS_COMPOSE_BIND_COMPOSED) uniform writeonly image2D composed;
layout(set = SET_PASS, binding = ATROUS_COMPOSE_BIND_ALBEDO, GBUFFER_ALBEDO) uniform readonly image2D albedo;
layout(set = SET_PASS, binding = ATROUS_COMPOSE_BIND_AMBIENT_ALBEDO, GBUFFER_ALBEDO)
    uniform readonly image2D ambientAlbedo;
layout(set = SET_PASS, binding = ATROUS_COMPOSE_BIND_SHADOWED) uniform readonly image2D shadowed;
layout(set = SET_PASS, binding = ATROUS_COMPOSE_BIND_LAMPED) uniform readonly image2D lamped;
layout(set = SET_PASS, binding = ATROUS_COMPOSE_BIND_LAMPED_SHARE, GBUFFER_LAMPED_SHARE)
    uniform readonly image2D lampedShare;
layout(set = SET_PASS, binding = ATROUS_COMPOSE_BIND_SHADOW, SHADOW_VISIBILITY) uniform readonly uimage2D shadow;
layout(set = SET_PASS, binding = ATROUS_COMPOSE_BIND_LAMP_SHADOW, SHADOW_VISIBILITY) uniform readonly uimage2D lampShadow;
layout(set = SET_PASS, binding = ATROUS_COMPOSE_BIND_SPECULAR) uniform readonly image2D specular;
layout(set = SET_PASS, binding = ATROUS_COMPOSE_BIND_SPECULAR_ALBEDO, GBUFFER_ALBEDO)
    uniform readonly image2D specularAlbedo;
layout(set = SET_PASS, binding = ATROUS_COMPOSE_BIND_PANE) uniform readonly image2D pane;
layout(set = SET_PASS, binding = ATROUS_COMPOSE_BIND_PANE_ALBEDO, GBUFFER_ALBEDO) uniform readonly image2D paneAlbedo;
layout(set = SET_PASS, binding = ATROUS_COMPOSE_BIND_LIFT) uniform readonly image2D lift;
layout(set = SET_PASS, binding = ATROUS_COMPOSE_BIND_STAGE_RECORD, GBUFFER_STAGE_RECORD) uniform readonly uimage2D
    stageRecord;
layout(set = SET_PASS, binding = ATROUS_COMPOSE_BIND_UPSCALE_MASKS, GBUFFER_UPSCALE_MASKS) uniform writeonly image2D
    upscaleMasks;
/// The light this level composed, where each pixel's field keeps it, for the split blend behind it: a scratch
/// level this level neither reads nor writes as its own.
layout(set = SET_PASS, binding = ATROUS_COMPOSE_BIND_SPLIT_LIGHT) uniform writeonly image2D splitLight;

#include "lib/resolve.glsl"

/// Writes the frame at `at` composed of the cascade's answer and its fill's, and the upscaler's masks
/// against it (`storeUpscaleMasks`). **And the light again where its field keeps it, in a frame whose water
/// splits pixels** (`AtrousConstants::mSplits`): a split pixel is blended with its neighbours behind this level
/// (`splitblend.comp`), which holds no pixel's light but its own.
void storeComposed(ivec2 at, ivec2 stored, vec3 bounce, vec3 fillShare)
{
    const vec3 light
        = resolvedLight(stored, imageLoad(direct, stored).rgb, bounce, fillShare, level.mShadowed, level.mLobed);
    RTX_STORE_COUNTED(composed, at, vec4(light, 1.0))
    if (level.mSplits != 0u)
        RTX_STORE_COUNTED(splitLight, stored, vec4(light, 1.0))
    if (ATROUS_UPSCALE_MASKS)
        storeUpscaleMasks(at, stored, light);
}
#endif

/// **The first level's taps from a tile in shared memory** (NRD's `RELAX_AtrousSmem`): every texel its 5×5
/// taps at step one and its 3×3 prefilter read around the workgroup, loaded once with its normal decoded
/// and its point rebuilt, where each was fetched, decoded and rebuilt by every one of the twenty-five
/// pixels whose taps reach it.
const int TILE_REACH = 2;
const uint TILE = ATROUS_WIDE ? ATROUS_WORKGROUP + 2u * uint(TILE_REACH) : 1u;

/// The fill's tile: a texel where the fill is the bounce whole (`ATROUS_HOLDS_FILL`) and nothing reads it,
/// since what a workgroup declares of shared memory is what lets another run beside it: the first level ran
/// 4 to 5% shorter without it on a low-end AMD integrated GPU
/// (`.notes/research/2026-11-13-amd-integrated-register-tiers.md`).
const uint FILL_TILE = ATROUS_HOLDS_FILL ? TILE : 1u;

/// Each texel of the tile: the light and its deviation, the fill, the decoded normal and the point. **Whether
/// a surface stands there in the frame is the deviation's sign**, which is never below nought where one does
/// and minus one where none does (`tileHolds`), as the clamp's ring marks a pixel with no mean
/// (`accumulateclamp.comp`): a float of its own a texel was 576 bytes of the tile.
shared vec4 gLight[TILE][TILE];
shared vec3 gFill[FILL_TILE][FILL_TILE];
shared vec3 gNormal[TILE][TILE];
shared vec3 gPosition[TILE][TILE];

/// Whether the tile's texel at `local` holds a surface.
bool tileHolds(ivec2 local)
{
    return gLight[local.y][local.x].a >= 0.0;
}

/// The B3 spline the wavelet is built from, as its 1D row: 1, 4, 6, 4, 1 over sixteen.
///
/// **A select and not a table, and that is a rule for every fixed table in this renderer.** `glslc` cannot
/// subscript a constant composite, so it copies the whole array into function storage once per subscript
/// *expression*, which on this hardware is scratch memory. `[[unroll]]` does not undo it, because the copy is
/// emitted before any loop is unrolled: a probe over three passes took sixteen such copies to fourteen and no
/// further, where stating the value instead took them to three.

float kernelAt(int offset)
{
    const int away = abs(offset);

    return away == 0 ? 6.0 / 16.0 : (away == 1 ? 4.0 / 16.0 : 1.0 / 16.0);
}

/// The narrow levels' row: ReLAX's 3×3 Gaussian (`RELAX_Atrous`), whose three sum to one.
float gaussianAt(int offset)
{
    return offset == 0 ? 0.44198 : 0.27901;
}

/// The variance at `at`, as a 3x3 Gaussian of the level's input over the surfaces around it.
///
/// **SVGF's prefilter, at the first level alone**: one pixel's estimate over a short history is itself
/// noisy, and an edge stopped by a noisy spread is a blotch.
float varianceAround(ivec2 local)
{
    float sum = 0.0;
    float weight = 0.0;
    for (int y = -1; y <= 1; ++y)
        for (int x = -1; x <= 1; ++x)
        {
            const ivec2 tap = local + ivec2(x, y);
            if (!tileHolds(tap))
                continue;

            const float w = tentWeight(ivec2(x, y));
            const float deviation = gLight[tap.y][tap.x].a;
            sum += deviation * deviation * w;
            weight += w;
        }

    // The centre is a surface, so the weight is at least a quarter.
    return sum / weight;
}

/// Where the trace's ray through `pixel` ended up, off its distance as the surface channel packs it,
/// through the eye that cast it. An arm's pixel rebuilt through the world's eye stood on a plane the
/// arm is not, and the plane test turned its neighbours away.
vec3 positionAt(ivec2 pixel, float packed)
{
    return positionAlong(eyeOfPixel(packed, level.mEyes), pixel, surfaceDistance(packed));
}

/// What one tap reads: whether a surface stands there in the frame, and its normal, point, light
/// and fill where one does.
struct Tapped
{
    bool mSurface;
    vec3 mNormal;
    vec3 mPosition;
    vec4 mLight;
    vec3 mFill;
};

/// A tap read from the images, for a pixel whose taps leave the tile.
Tapped fetchedTap(ivec2 tap)
{
    if (outsideOf(tap, uvec2(level.mEyes.mWorld.mWidth, level.mEyes.mWorld.mHeight)))
        return Tapped(false, vec3(0.0), vec3(0.0), vec4(0.0), vec3(0.0));

    const ivec2 stored = storedAt(tap, level.mEyes.mWorld.mWidth, fieldSwapOf(level.mFrame));
    const vec2 there = texelFetch(surfaceChannel, stored, 0).rg;
    if (there.x == SURFACE_NO_NORMAL)
        return Tapped(false, vec3(0.0), vec3(0.0), vec4(0.0), vec3(0.0));

    return Tapped(true, unpackSurfaceNormal(there.x), positionAt(tap, there.y), texelFetch(source, stored, 0),
        ATROUS_HOLDS_FILL ? texelFetch(fillSource, stored, 0).rgb : vec3(0.0));
}

Tapped tiledTap(ivec2 local)
{
    return Tapped(tileHolds(local), gNormal[local.y][local.x], gPosition[local.y][local.x], gLight[local.y][local.x],
        ATROUS_HOLDS_FILL ? gFill[local.y][local.x] : vec3(0.0));
}

/// Loads the first level's tile around the workgroup at `origin`. **Every load at a pixel clamped
/// into the frame**, and one outside it marked as no surface, for the reason `accumulateclamp.comp`
/// gives: the device runs without robust image access.
void loadTile(ivec2 origin)
{
    const uint threads = ATROUS_WORKGROUP * ATROUS_WORKGROUP;
    const ivec2 last = ivec2(level.mEyes.mWorld.mWidth, level.mEyes.mWorld.mHeight) - 1;
    for (uint i = gl_LocalInvocationIndex; i < TILE * TILE; i += threads)
    {
        const uvec2 square = uvec2(i % TILE, i / TILE);
        const ivec2 pixel = origin - TILE_REACH + ivec2(square);
        const ivec2 inside = clamp(pixel, ivec2(0), last);
        const ivec2 insideStored = storedAt(inside, level.mEyes.mWorld.mWidth, fieldSwapOf(level.mFrame));
        const vec2 there = texelFetch(surfaceChannel, insideStored, 0).rg;
        const bool surface = pixel == inside && there.x != SURFACE_NO_NORMAL;
        const vec4 light = texelFetch(source, insideStored, 0);
        gLight[square.y][square.x] = vec4(light.rgb, surface ? light.a : -1.0);
        if (ATROUS_HOLDS_FILL)
            gFill[square.y][square.x] = texelFetch(fillSource, insideStored, 0).rgb;
        gNormal[square.y][square.x] = surface ? unpackSurfaceNormal(there.x) : vec3(0.0);
        gPosition[square.y][square.x] = positionAt(inside, there.y);
    }
    barrier();
}

void main()
{
    const ivec2 at = ivec2(gl_GlobalInvocationID.xy);

    // Every thread of the workgroup loads its share of the tile, the ones past the frame included.
    if (ATROUS_WIDE)
        loadTile(ivec2(gl_WorkGroupID.xy * ATROUS_WORKGROUP));

    if (outsideOf(uvec2(at), uvec2(level.mEyes.mWorld.mWidth, level.mEyes.mWorld.mHeight)))
        return;
    const ivec2 stored = storedAt(at, level.mEyes.mWorld.mWidth, fieldSwapOf(level.mFrame));

    const vec2 seen = texelFetch(surfaceChannel, stored, 0).rg;

    // A pixel with no surface under it has nothing to filter and nothing to say to its neighbours.
    if (seen.x == SURFACE_NO_NORMAL)
    {
#ifdef ATROUS_COMPOSE
        {
            const vec3 bounced = texelFetch(source, stored, 0).rgb;
            storeComposed(at, stored, bounced, ATROUS_HOLDS_FILL ? texelFetch(fillSource, stored, 0).rgb : bounced);
        }
#endif
        if (STORES_LEVEL)
        {
            RTX_STORE_COUNTED(filtered, stored, texelFetch(source, stored, 0))
            RTX_STORE_COUNTED(fillFiltered, stored, texelFetch(fillSource, stored, 0))
        }
        return;
    }

    // The first level's centre as its tile holds it, decoded and rebuilt once.
    const ivec2 local = ivec2(gl_LocalInvocationID.xy) + TILE_REACH;
    const vec3 normal = ATROUS_WIDE ? gNormal[local.y][local.x] : unpackSurfaceNormal(seen.x);
    const float away = surfaceDistance(seen.y);
    const vec3 position = ATROUS_WIDE ? gPosition[local.y][local.x] : positionAt(at, seen.y);

    // What one pixel covers where this surface is, which is the scale every plane offset below is measured
    // against.
    const float footprint = footprintAlong(eyeOfPixel(seen.y, level.mEyes), away);

    // Whether this level rebuilds the pixel's history, and how far apart its taps stand. A pixel
    // with a surface holds one frame at least.
    const vec4 fillCentre = texelFetch(fillSource, stored, 0);
    const float frames = ATROUS_WIDE ? fillCentre.a : 0.0;
    const float held = level.mFixFrames > 0.0 ? frames : 0.0;
    const bool fixing = held > 0.0 && held <= level.mFixFrames;
    // The first level steps one pixel, which its tile holds the taps of; a narrow level its own.
    const int step = fixing ? int(floor(ACCUMULATE_FIX_STRIDE / (1.0 + held) + 0.5))
                            : (ATROUS_WIDE ? 1 : int(level.mStep));
    const int reach = ATROUS_WIDE ? TILE_REACH : 1;

    // **The outer taps off their lattice past `ATROUS_JITTER_STEP`**, ReLAX's offset: by a hash of the
    // pixel and the frame, so `repeat` draws it again, and truncated as ReLAX truncates it.
    uint taps = seededKey(pixelKey(uvec2(at)) + SEED_WAVELET_TAPS, level.mFrame);
    const vec2 drawn = vec2(randomNext(taps), randomNext(taps));
    const bool jitters = !fixing && uint(step) > ATROUS_JITTER_STEP;
    const ivec2 offset = jitters ? ivec2(float(step) * 0.5 * (drawn - 0.5)) : ivec2(0);

    // **How noisy this pixel still is, which is what makes the brightness test mean anything.** A
    // difference of one against a variance of four is nothing; the same difference against a settled pixel
    // is an edge. The epsilon is a divide guard and nothing else.
    const vec4 centre = ATROUS_WIDE ? gLight[local.y][local.x] : texelFetch(source, stored, 0);
    const float noise = ATROUS_WIDE ? varianceAround(local) : centre.a * centre.a;
    const float here = dot(centre.rgb, LUMINANCE_WEIGHTS);

    // What the average leaves of the variance, for the next level: each tap's own, by the square of
    // its weight, over the square of the whole — the variance of a weighted mean of independent
    // samples.
    vec3 sum = vec3(0.0);
    vec3 sumFill = vec3(0.0);
    float weight = 0.0;
    float variance = 0.0;

    for (int y = -reach; y <= reach; ++y)
        for (int x = -reach; x <= reach; ++x)
        {
            const ivec2 tap = at + ivec2(x, y) * step + (x == 0 && y == 0 ? ivec2(0) : offset);
            // A branch only the history fix's pixels take, whose taps leave the tile: the measurement
            // `AtrousPass` records is of the level with it.
            const Tapped tapped = ATROUS_WIDE && !fixing ? tiledTap(local + ivec2(x, y)) : fetchedTap(tap);
            if (!tapped.mSurface)
                continue;

            // Two surfaces are the same surface where they face the same way and lie in the same
            // plane. Both tests are needed: a facing test alone joins two parallel walls a room
            // apart, and a plane test alone joins a floor to the wall standing on it.
            const FacingWeights faced = facingWeights(normal, tapped.mNormal);
            const float facing = fixing ? faced.mFix : faced.mFilter;
            const float coplanar = coplanarWeight(normal, position, tapped.mPosition, footprint);

            // The third of SVGF's three, and the only one about the light rather than the surface.
            // **None in the history fix**, whose centre holds too few frames to have a spread.
            const vec4 light = tapped.mLight;
            const float tapVariance = light.a * light.a;
            const float spread = ATROUS_LUMINANCE_SIGMA * sqrt(0.5 * (noise + tapVariance)) + 1e-4;
            const float lit = fixing ? 1.0 : exp(-abs(here - dot(light.rgb, LUMINANCE_WEIGHTS)) / spread);
            const float kernel
                = fixing ? 1.0 : (ATROUS_WIDE ? kernelAt(x) * kernelAt(y) : gaussianAt(x) * gaussianAt(y));

            const float w = kernel * facing * coplanar * lit;
            sum += light.rgb * w;
            if (ATROUS_HOLDS_FILL)
                sumFill += tapped.mFill * w;
            weight += w;
            variance += tapVariance * w * w;
        }

    // The centre always passes its own tests, so the weight can only be zero if it underflowed.
    vec4 answer = weight > 0.0 ? vec4(sum / weight, sqrt(variance) / weight) : centre;
    vec4 answerFill = vec4(ATROUS_HOLDS_FILL ? (weight > 0.0 ? sumFill / weight : fillCentre.rgb) : vec3(0.0), frames);
    uint rounding = seededKey(pixelKey(uvec2(at)) + SEED_BOUNCE_HISTORY_ROUNDING, level.mFrame);
    if (ATROUS_WIDE)
        roundedToHalves(answer, answerFill, rounding);
#ifdef ATROUS_COMPOSE
    // **Composed from the halves a stored level would hold**, so the frame is the one the composite
    // made of them: the same light to the bit, and no level written for a pass to read back.
    storeComposed(at, stored, nearestHalf(answer).rgb, nearestHalf(ATROUS_HOLDS_FILL ? answerFill : answer).rgb);
#endif
    if (STORES_LEVEL)
    {
        RTX_STORE_COUNTED(filtered, stored, ATROUS_WIDE ? answer : nearestHalf(answer))
        RTX_STORE_COUNTED(fillFiltered, stored, ATROUS_WIDE ? answerFill : nearestHalf(answerFill))
    }
    if (fixing)
        RTX_STORE_WORDS(fast, stored,
            uvec4(packRgb9e5(answer.rgb), ATROUS_HOLDS_FILL ? packRgb9e5(answerFill.rgb) : 0u, 0u, 0u))
}

#endif
