#ifndef OPENMW_COMPONENTS_RTX_SHADERS_GBUFFER_H
#define OPENMW_COMPONENTS_RTX_SHADERS_GBUFFER_H

#include "camera.h"
#include "hosttypes.h"
#include "octahedral.h"
#include "portable.h"
#include "storageformat.h"

// What each channel of the G-buffer is made of, said once for both sides that have to agree.
//
// **A shader's layout qualifier and the format its image was created with are one fact.** A mismatch
// is not a compile error and not a validation *error*: the layers warn of "undefined values to the
// whole image", a whole channel of the frame wrong silently, and a release build has no layers.
//
// **What the backdrop is drawn through is four bytes, because every term of it is a fraction**: a
// product of coverages and transmittances, each from nought to one, so `R8G8B8A8_UNORM` holds the
// range at 1/255 steps, the step a picture's alpha is written at anyway. Four megabytes at 1080p
// against the sixteen a half-float image would take.
//
// **A motion vector is a half, because a reprojection is bounded.** `PREVIOUS_SCREEN_REACH` holds it
// to one screen outside the frame either way, so the largest vector a 1920-wide render can carry is
// 3840, where a half's step is two pixels on a vector that left the screen twice over. Inside the
// frame, where a vector is read, that step is a sixtieth of a pixel at sixteen and a thousandth at
// one.
//
// **Its third half is the step in distance**, which is never longer than the eye and the surface
// moved in a frame. A half rounds it by 2^-11 of itself, under a twentieth of the plane a history
// is matched within (`ACCUMULATE_PLANE`, 1.2% of the distance at a field of sixty degrees). Eight
// bytes a pixel: there is no three-half storage format, and the fourth stays nought.
//
// **The surface is one texel of two floats: the normal as a code, and the distance whole.** The
// filters tell two surfaces apart by them and the cascade reads both at every tap, twenty-five times
// a pixel at each level, so one fetch of eight bytes and not two of sixteen. The distance is whole
// because the plane test measures offsets of a fraction of a pixel's footprint at any distance. The
// normal is `packSurfaceNormal`'s code, twelve bits an octahedral axis: 0.06 degrees at the worst
// against the six degrees of tilt the cascade's `pow(dot, 128)` cuts a tap at. A float and not a
// word, because the digest and every reader load the channels as floats, and a code under 2^24 is a
// float exactly.
//
// So each format is one line naming a `storageformat.h` layout, which is both the qualifier the
// shader declares and what the host creates the image as.

// **The radiance channels are the ones with no format here.** How wide they are is a run's choice
// (`Rtx::RadianceWidth`), so the host picks between `GBUFFER_RADIANCE_SHOWN` and
// `GBUFFER_RADIANCE_SUMMED` at creation, and every shader that reads or writes one declares it with
// no format at all and lets the load or the store convert. `requirements.cpp` asks the device for
// both halves of that.

#define GBUFFER_RADIANCE_SHOWN STORAGE_RGBA16F
#define GBUFFER_RADIANCE_SUMMED STORAGE_RGBA32F
#define GBUFFER_ALBEDO STORAGE_RGBA16F
#define GBUFFER_SURFACE STORAGE_RG32F
#define GBUFFER_MOTION STORAGE_RGBA16F
#define GBUFFER_LAYER STORAGE_RGBA16F
#define GBUFFER_BACKDROP STORAGE_RGBA8
#define GBUFFER_UPSCALE_MASKS STORAGE_RG8

// **What the trace hands its later stages, beside the channels and not among them**: words that
// say which ray to cast again (`StageRecord`), and the path's throughput to the solid whole, so a
// stage's light times it is the product the trace made — a half's three digits would take the
// bounce's last ones off it in a reference.
#define GBUFFER_STAGE_RECORD STORAGE_RGBA32UI
#define GBUFFER_STAGE_THROUGHPUT STORAGE_RGBA32F

// **And the surface's share of Night-Eye's lift as the trace holds it, three halves**, so the layers' stage
// composes the lift channel once, in the trace's order.
#define GBUFFER_STAGE_LIFT STORAGE_RG32UI

// **And the solid's hit with the ray that met it**, so a stage resolves the trace's surface without
// a traversal: the instance's slot, the triangle and the barycentrics' bits; and the ray's start
// with the cone's width where it landed, its direction with the distance, whole floats, so the
// resolve reads what the trace's read.
#define GBUFFER_STAGE_HIT STORAGE_RGBA32UI
#define GBUFFER_STAGE_RAY STORAGE_RGBA32F

// **And the paint of the layer that lies on the solid** (`STAGE_PAINT`), which the paint stage resolves, four words of
// two halves, the albedo channels' own width: what it reflects and covers, and how far past it the solid's rays leave
// from.
#define GBUFFER_STAGE_PAINT STORAGE_RGBA32UI

// **And how far toward the eye the solid's relief showed its texture** (`Surface::mRelief`), and how much
// deeper it stood (`Surface::mReliefMarched`), whole floats, so a stage resolves the surface the direct stage's
// march found without marching again, and that stage reads the depth back past its rays.
#define GBUFFER_STAGE_RELIEF STORAGE_RG32F

// **And what the bounce hands its landing**: the bits of three floats, what light along the bounce
// is worth or what arrived along it, and the lobe's modulation as the shared-exponent word it is
// made from, so the landing divides by the number the lamps' half did.
#define GBUFFER_STAGE_BOUNCE STORAGE_RGBA32UI

// **And what the sun's shafts made of the eye's water column, three halves**, which the media stage
// marched and every layer under the water in front of the eye scales its own column's beam by, so the
// layers' stage traces no ray for its columns (`ColumnRun::mRatio`). Halves, because the ratio is a
// march of `WATER_SHAFT_STEPS` samples whose noise is far past a half's rounding.
#define GBUFFER_STAGE_SHAFTS STORAGE_RG32UI

// **And the lamps each pixel's two lamp rays reached**, two rows of the light table, which the lists' pass makes
// this frame's lamp lists of (`lamplists.comp`).
#define GBUFFER_STAGE_LAMPS_SEEN STORAGE_RG32UI

// **The share of the lamps' light that got through, a fraction and not a bit** (`CHANNEL_LAMPED_SHARE`): a
// sixteen-bit unorm, which holds one and nought exactly (`packLampedShare`) and a share's steps at 1/65535, or at
// `LAMPED_SHARE_SPAN` of them where a surface can have a lobe, past every share a pixel of a frame can tell from its
// neighbour.
#define GBUFFER_LAMPED_SHARE STORAGE_R16

// Which binding of `SET_CHANNELS` each channel is, named so that the shader's layout qualifiers and
// the C++ layout and writes cannot agree only for as long as nobody reorders a list.

#ifdef RTX_HOST
namespace Rtx::Shaders
{
#endif

    /// What the trace resolved on its own: direct light, emission, the sky, water and the fog.
    const uint CHANNEL_DIRECT = 0;

    /// The one bounce's diffuse light, demodulated — the channel the wavelet filters.
    const uint CHANNEL_INDIRECT = 1;

    /// What the composite multiplies the bounce back in by: the diffuse albedo.
    const uint CHANNEL_ALBEDO = 2;

    /// The shading normal, `packSurfaceNormal`, and the distance from the eye along the pixel's ray:
    /// what a filter compares surfaces by, and where the eye's view ends.
    const uint CHANNEL_SURFACE = 3;

    /// Where things stood on the previous frame's screen, and how far from the previous eye: in
    /// `xy` the step on the screen in pixels, and in `z` how much farther from the previous eye
    /// the surface stood than it stands from this one — a 2.5D motion vector. The distance is what
    /// tells a history the eye walked toward from a history of another surface.
    const uint CHANNEL_MOTION = 4;

    /// How much of the backdrop a pixel still shows, for the pass that draws it, and what the arms
    /// let through, for the puffs' composite.
    const uint CHANNEL_BACKDROP = 5;

    /// The sprites the trace found in front of the surface, kept apart from it and lit where they
    /// stand: their colour, what they let through, and which eye the pixel's ray left, as
    /// `visibility.comp` stores them. The light is all the composite takes from here: what a puff's
    /// shape is, what hides it and what the cloud shells add are answered along the shown pixel's own
    /// ray by `spritecomposite.rgen`, so no puff goes through the denoiser or an upscaler, and
    /// nothing the composite draws moves with the jitter the traced grid is sampled at.
    const uint CHANNEL_PUFFS = 6;

    /// What the sky's source — the sun, or a moon at night — adds to what the eye sees as though
    /// its ray got through, in `rgb`, the albedo, the lobe and the path's transmittance already in;
    /// and in `a` whether the ray did and how wide its penumbra is (`packShadowAlpha`). What the eye
    /// sees is the solid it found, or what the water reflects and what is seen through it. The bit
    /// the shadow denoiser filters in its place: `rgb` is exact per pixel, so a texture under a
    /// penumbra stays sharp. What a translucent surface on the way lets through is drawn into the bit
    /// and not carried in `rgb`, which one ray's through would leave noisy. Nought, open and
    /// `SHADOW_PENUMBRA_CLEAR` wherever nothing split it off, which no filter reads as a shadow.
    ///
    /// **The sky's alone, and the lamps' beside it in `CHANNEL_LAMPED`**, each filtered as a field
    /// of its own: one bit a pixel, drawn between the two by the light each adds, carried the lamp's
    /// open bit across a face's edge and lit a face in the sun's shadow with the sun, a bright line
    /// along every such edge a PBR replacer's lobe made strong.
    ///
    /// **The penumbra is the alpha's magnitude** and whether the ray got through its sign, open where
    /// the sign is clear. The penumbra is the radius in the pixel's own footprints: the ray's
    /// distance to what stopped it, times the tangent of the source's half angle (`skyPenumbra`), or
    /// over what is left of the way to the lamp for `CHANNEL_LAMPED` (`lampPenumbra`).
    /// `SHADOW_PENUMBRA_CLEAR` where the ray got through, or nothing was split off. What the shadow
    /// denoiser sizes its reach by (NVIDIA's SIGMA sizes its blur the same way): a hard shadow is
    /// noiseless, and a reach wider than its penumbra is what blurs it. In the sign, because a
    /// radius never spends it, so a shadow pass reads both in one load.
    const uint CHANNEL_SHADOWED = 7;

    /// What the lobe of the solid the eye found reflects of its lamps and its one bounce, times the
    /// path's transmittance, per unit of `CHANNEL_SPECULAR_ALBEDO`, in `rgb`, and the lobe's
    /// perceptual roughness in `a`: the glossy light a PBR replacer's surface sends, which the glossy
    /// filter takes over time and nothing takes across the screen. Nought and `SPECULAR_NO_LOBE`
    /// wherever there is no specular half, which is every vanilla surface.
    const uint CHANNEL_SPECULAR = 8;

    /// The roughness `CHANNEL_SPECULAR` holds where there is no lobe: below every roughness, so the
    /// glossy filter tells a surface with nothing to reflect from a lobe whose draw this frame
    /// returned nought.
    const float SPECULAR_NO_LOBE = -1.0f;

    /// What the see-through layers in front of the surface send of the light a path end drew to their
    /// diffuse halves — each times what the layers and the media in front of it let through and its
    /// own opacity — divided by `CHANNEL_PANE_ALBEDO`, in `rgb`: the channel the pane filter averages
    /// over time. A pane is shaded at the end of a path, one occlusion ray, one lamp and one sun ray a
    /// frame, so this is as noisy as a bounce and nothing else takes it. Nought where no layer stands.
    /// What a layer glows with is deterministic, and stays in `CHANNEL_DIRECT`, and so does what its
    /// lobe reflects, unfiltered (`PaneStack::mDrawn` says why).
    const uint CHANNEL_PANE = 9;

    /// What `CHANNEL_PANE` is multiplied back by: the layers' albedos, each times the same weight,
    /// in `rgb`, held at `PANE_ALBEDO_FLOOR` from below. Demodulated for the reason the bounce is,
    /// so texture a history is reprojected across stays sharp.
    const uint CHANNEL_PANE_ALBEDO = 10;

    /// The nearest layer's own surface, as `CHANNEL_SURFACE` holds the solid's — the normal's code,
    /// and the distance along the ray with the arms' flag in its sign — and its own motion, as `CHANNEL_MOTION` holds
    /// the solid's: what the pane filter's history is matched and reprojected by. `SURFACE_NO_NORMAL` and nought where
    /// no layer stands.
    const uint CHANNEL_PANE_SURFACE = 11;
    const uint CHANNEL_PANE_MOTION = 12;

    /// What the upscaler is told its motion vector does not describe: the share of the pixel's light
    /// whose image moves apart from `CHANNEL_MOTION`, each share times how far apart —
    /// `motionsApart`. In `r` the see-through layers', which move by the nearest layer's own motion:
    /// FSR's reactive mask. In `g` what a water path found, which moves by the parallax of an image
    /// the waves bend: its transparency and composition mask. Nought wherever the eye and the world
    /// stand still, so no still picture is touched.
    const uint CHANNEL_UPSCALE_MASKS = 13;

    /// The share of `CHANNEL_INDIRECT` that is the fill, demodulated as it is, and the ambient
    /// albedo it is multiplied back by in place of `CHANNEL_ALBEDO`: the rasterizer's ambient term,
    /// `A × ambient` beside `D × lit`. The wavelet filters the fill with the weights it takes for the
    /// whole bounce.
    const uint CHANNEL_FILL = 14;
    const uint CHANNEL_AMBIENT_ALBEDO = 15;

    /// What Night-Eye adds to the light the pixel shows (`liftLightOf`): each lit surface the eye's path ends on,
    /// its ambient albedo (`liftOf`) by the share of the pixel that surface is, lit by the lift at the eye's white.
    /// The composite adds it to the frame before the upscaler, which reconstructs it with the rest, and the meter
    /// takes it back off what it measures. A radiance channel, for the reason the others are.
    const uint CHANNEL_LIFT = 16;

    /// The penumbra where no ray was stopped: the largest half, past every penumbra a frame can hold
    /// in pixels.
    const float SHADOW_PENUMBRA_CLEAR = 65504.0f;

    /// What it holds where the bit was drawn from among sources — the sun or a moon, one lamp of
    /// several, or the water's two legs — open or not: such a bit is noise whatever its penumbra,
    /// since the next frame may draw another source, and it takes every step the shadow denoiser's
    /// levels have (`SHADOW_FILTER_LEVELS`, whose widest is four pixels).
    const float SHADOW_PENUMBRA_DRAWN = 8.0f;

    /// The most a penumbra is stretched onto the receiver it falls on (`receiverStretch`): eight, a
    /// light 83 degrees off the receiver's normal. Past it the stretch runs to infinity at the
    /// terminator, where the light is gone anyway.
    const float SHADOW_PENUMBRA_STRETCH = 8.0f;

    /// The share of a pixel's light under which a source is never the one its shadow bit is drawn
    /// from: its light rides the drawn source's bit, and that bit counts as drawn only where its own
    /// source carries less than all but this share. What a run asks for,
    /// `VisibilityConstants::mShadowFloor`, unless it names another.
    ///
    /// **Nought, so every source draws its own bit.** At the dawn deck, under the moons, a floor of
    /// 1/64 left the noise where it was on every leg and raised the bias by 0.07 to 0.12 of a level,
    /// and 1/256 by 0.03: the moonlight a floor rides on the sun's bit is lost wherever the sun is
    /// shadowed and the moon is not.
    const float SHADOW_DRAW_FLOOR = 0.0f;

    /// How many lamp candidates a shading point that composes its light draws from its cell, where
    /// the cell holds more (`weighLamps`); nought walks every lamp. What a run asks for,
    /// `VisibilityConstants::mLampCandidates`, unless it names another.
    const uint LAMP_CANDIDATES = 8u;

    /// What `CHANNEL_SPECULAR` is multiplied back by: the lobe's split-sum specular albedo
    /// (`specularModulation`), held at `SPECULAR_ALBEDO_FLOOR` from below, and one wherever there
    /// is no lobe. Demodulated for the reason the bounce is: the glossy filter's bilinear history blurs
    /// what it averages, and a replacer's reflectance is detail the light behind it is not.
    const uint CHANNEL_SPECULAR_ALBEDO = 17;

    /// What every lamp's diffuse half adds to what the eye sees as though their rays got through, summed, and in
    /// `a` whether any of the light got through and the penumbra (`packShadowAlpha`): `CHANNEL_SHADOWED`'s record
    /// for the lamps, which the shadow denoiser filters as a field of its own beside the sky's.
    const uint CHANNEL_LAMPED = 18;

    /// How much of `CHANNEL_LAMPED`'s light got through, as `packLampedShare` holds it: Heitz et al. 2018's ratio
    /// estimator over two strata, the lamps on the tile's list and the rest, a ray each, each stratum's visibility
    /// weighed by its share of the light (`weighLampStrata`), and by what the held lamp's share of the diffuse light
    /// is to its odds, one where the surface has no lobe (`HeldLamps::mWeight`). **One fraction and not a bit a
    /// stratum**: the fraction estimates the same share of the same light whatever the list holds, so the shadow
    /// denoiser blends neighbours and frames whose lists differ (`docs/architecture.md`, "The lamps' draw is two
    /// strata, their visibility one fraction").
    const uint CHANNEL_LAMPED_SHARE = 19;

    /// How many channels the set declares, which is the last of them and one more.
    const uint CHANNEL_COUNT = 20;

    /// Where the set binds what the trace hands its later stages, after the channels: the record of
    /// each pixel's solid (`StageRecord`), the throughput to it, the surface's lift, and the solid's
    /// hit with the ray's start and direction (`storeStageSolid`); what the bounce hands its landing
    /// (`storeBounce`); the landing's hit, laid out as the solid's (`storeLandingHit`); and, past the
    /// tile lists, how far toward the eye the solid's relief showed its texture (`STAGE_RELIEF`) and what
    /// the shafts made of the eye's water column (`STAGE_SHAFTS`). **The
    /// landing's apart from the solid's for every bounce ray but the frame's last**, because a ray
    /// after it leaves the solid again; the last stores its landing in the solid's place
    /// (`GBuffer::declareStages`). In fields, as the trace writes them; no channel, so nothing reads
    /// them back or digests them.
    const uint STAGE_RECORD = CHANNEL_COUNT;
    const uint STAGE_THROUGHPUT = CHANNEL_COUNT + 1u;
    const uint STAGE_LIFT = CHANNEL_COUNT + 2u;
    const uint STAGE_HIT = CHANNEL_COUNT + 3u;
    const uint STAGE_RAY_FROM = CHANNEL_COUNT + 4u;
    const uint STAGE_RAY_ALONG = CHANNEL_COUNT + 5u;
    const uint STAGE_BOUNCE = CHANNEL_COUNT + 6u;
    const uint STAGE_LANDING_HIT = CHANNEL_COUNT + 7u;
    const uint STAGE_LANDING_RAY_FROM = CHANNEL_COUNT + 8u;
    const uint STAGE_LANDING_RAY_ALONG = CHANNEL_COUNT + 9u;

    /// The most bounce rays the eye's surface traces a frame, `[RTX] bounce rays`'s top: the landing's
    /// list keeps a head for each (`STAGE_DISPATCH_LANDING`). Four halves a bounce's noise,
    /// `1 / sqrt(4)`, at four times its cost; eight cost the desk three times a frame of one ray
    /// (`docs/research/2026-11-01-bounce-rays.md`).
    const uint MAX_BOUNCE_RAYS = 4u;

    /// And the lists the later stages run over (`StageTiles`): a storage buffer, its head each
    /// list's indirect dispatch, a `VkDispatchIndirectCommand` and a word beside it that counts what
    /// the list holds, the media stage's, the water's, the layers', the solid's and the paint's (`STAGE_LIST_*`), and a
    /// landing's for each bounce ray last (`STAGE_DISPATCH_LANDING` and the `MAX_BOUNCE_RAYS - 1`
    /// after it); after it the tile lists one after the other, a workgroup of the stored layout each
    /// as `x | y << 16`, and then the pixels whose bounce landed (`appendLandings`). **The landings
    /// in two runs**: those whose gather runs from the array's start, and those whose gather is drawn
    /// off (`indirectGatherDrawn`) from its end, so a warp of the landing's stage holds one kind or
    /// the other.
    ///
    /// **A head a ray, cleared with the rest as the frame begins, and one array every ray writes
    /// again**: the bounce of ray `r` appends to its own head, so nothing is cleared between the
    /// rays' dispatches, and the barrier before each stage (`GBuffer::handToStage`) has the landing of
    /// ray `r` read the array before the bounce of ray `r + 1` writes it.
    ///
    /// **A dispatch in rows of `STAGE_DISPATCH_ROW` workgroups**: a list of a native 1440p trace's
    /// landings is 115,200 workgroups, and a dispatch is only promised 65,535 along each axis.
    const uint STAGE_TILES = CHANNEL_COUNT + 10u;
    const uint STAGE_LIST_MEDIA = 0u;
    const uint STAGE_LIST_WATER = 1u;

    /// **The layers' and the solid's lists a class each** (`STAGE_CLASS_*`): the tiles whose layers, or whose
    /// solids, wear neither maps nor a relief, the maps, and a relief, each run by its own kernel, as Uncharted 4's
    /// deferred pass runs a permutation a tile by its material features (`stageClassOf`). Every tile stands in
    /// one solid list, which `direct`, the bounce and the ambient's stage run over.
    const uint STAGE_CLASSES = 3u;

    /// Which kernel a tile's surfaces ask of a stage (`stageClassOf`), in the order each asks more than the one
    /// before: neither maps nor a relief, the maps, and a relief, which only a mapped surface carries.
    const uint STAGE_CLASS_PLAIN = 0u;
    const uint STAGE_CLASS_MAPS = 1u;
    const uint STAGE_CLASS_RELIEF = 2u;
    const uint STAGE_LIST_PANES = 2u;
    const uint STAGE_LIST_SOLID = STAGE_LIST_PANES + STAGE_CLASSES;

    /// And the tiles a decal lies in (`STAGE_DECAL_LIES`), which the paint stage runs over.
    const uint STAGE_LIST_PAINT = STAGE_LIST_SOLID + STAGE_CLASSES;
    const uint STAGE_LISTS = STAGE_LIST_PAINT + 1u;
    const uint STAGE_DISPATCH_LANDING = STAGE_LISTS;
    const uint STAGE_DISPATCHES = STAGE_LISTS + MAX_BOUNCE_RAYS;
    const uint STAGE_TILES_HEAD_WORDS = 4u * STAGE_DISPATCHES + 2u * MAX_BOUNCE_RAYS;
    const uint STAGE_DISPATCH_ROW = 1024u;

    /// The stage image the relief's march stores (`storeStageSolid`), **past the tile lists**, so every
    /// binding before it stands where it stood and a tuple that marches no relief compiles as it did
    /// before the march existed (`HAS_RELIEF`).
    const uint STAGE_RELIEF = CHANNEL_COUNT + 11u;

    /// The shaft ratio of the eye's water column the media stage hands the layers' stage
    /// (`GBUFFER_STAGE_SHAFTS`), past the relief for the reason the relief stands past the lists.
    const uint STAGE_SHAFTS = CHANNEL_COUNT + 12u;

    /// The lamps each pixel's lamp rays reached, which the direct stage writes and the lists' pass reads
    /// (`GBUFFER_STAGE_LAMPS_SEEN`).
    const uint STAGE_LAMPS_SEEN = CHANNEL_COUNT + 13u;

    /// The paint of the layer that lies on the solid, where the record says one does (`STAGE_DECAL_LIES`), which the
    /// paint stage resolves (`storeStagePaint`) and every stage after it that resolves the solid lays over it
    /// (`storedSolidOf`).
    const uint STAGE_PAINT = CHANNEL_COUNT + 14u;

    /// How many bindings the set holds: the channels, the stage images, the tile lists, the relief, the
    /// shafts, the lamps seen and the paint.
    const uint CHANNEL_SET_BINDINGS = CHANNEL_COUNT + 15u;

    /// Whether `binding` of the set is a stage image: every binding past the channels but the tile
    /// lists, which are a buffer.
    RTX_CONSTEXPR bool isStageImage(uint binding)
    {
        return binding >= STAGE_RECORD && binding < CHANNEL_SET_BINDINGS && binding != STAGE_TILES;
    }

    /// Whether a channel is stored in the pixel's checkerboard field, which every channel the
    /// composite reads is. **The ones only the passes after it read stay in the frame's own order** —
    /// the upscaler's masks, the backdrop and the puffs — since those passes sample the first by a
    /// coordinate relative to the frame, which a filter over a field would blend from pixels that are
    /// not neighbours.
    RTX_CONSTEXPR bool channelInFields(uint channel)
    {
        return channel != CHANNEL_UPSCALE_MASKS && channel != CHANNEL_BACKDROP && channel != CHANNEL_PUFFS;
    }

#ifdef RTX_HOST
    static_assert(!channelInFields(CHANNEL_UPSCALE_MASKS),
        "the upscaler samples the masks with a filter, which a field cannot take");
    static_assert(channelInFields(CHANNEL_LIFT), "the composite reads the lift where it reads the light it adds to");
#endif

    /// How far apart, in traced pixels, an image and the motion vector its pixel is handed may move
    /// in one frame before the upscaler is told to trust none of that image's history: half a
    /// pixel, where a bilinear fetch of the history has left the texel it belongs to for another.
    const float MISMOVED_FULL = 0.5f;

    /// The least specular albedo `CHANNEL_SPECULAR` is divided by, a channel at a time
    /// (`specularModulation`), since dividing by nearly nought would hand the glossy filter a number
    /// a radiance channel of halves cannot hold. **A floor and not a switch**: a channel replaced by
    /// one under it handed the filter quotients 255 times apart either side of the line where the
    /// albedo crosses it, and a history blended across that line drew it. A texel's step, as
    /// `PANE_ALBEDO_FLOOR` is.
    const float SPECULAR_ALBEDO_FLOOR = 1.0f / 255.0f;

    /// The least albedo `CHANNEL_PANE` is divided by, a channel at a time: under it the layers are
    /// black there, they send next to nothing to the channel, and dividing it by nearly nought would
    /// hand the filter a number the albedo channel's halves cannot bring back. A floor and not a
    /// switch, for `SPECULAR_ALBEDO_FLOOR`'s reason. A texel's step.
    const float PANE_ALBEDO_FLOOR = 1.0f / 255.0f;

    /// How many steps either side of nought the surface channel holds an octahedral axis at: twelve
    /// bits an axis, the second over the first, so a code is under 2^24 and a float holds it exactly. **Fields
    /// and not base 4095**, which every decode of every tap took apart by a divide and a modulo: a field leaves
    /// one value of its 4096 unused.
    const uint SURFACE_NORMAL_STEPS = 2047u;
    const uint SURFACE_NORMAL_AXIS_BITS = 12u;
    const uint SURFACE_NORMAL_AXIS_MASK = (1u << SURFACE_NORMAL_AXIS_BITS) - 1u;
    const float SURFACE_NORMAL_STEP = 1.0f / float(SURFACE_NORMAL_STEPS);

    /// The code of a pixel with no surface: below every code a normal packs to, and so apart from
    /// all of them.
    const float SURFACE_NO_NORMAL = -1.0f;

    /// A unit normal as the surface channel's code, or `SURFACE_NO_NORMAL` for nought — the sky's and
    /// a ray's that found nothing, which has no direction to fold.
    RTX_SHADER float packSurfaceNormal(vec3 normal)
    {
        if (!octahedralDirected(normal))
            return SURFACE_NO_NORMAL;

        const uvec2 code = octahedralCode(normal, SURFACE_NORMAL_STEPS);
        return float(code[0] | code[1] << SURFACE_NORMAL_AXIS_BITS);
    }

    /// The unit normal a code stands for, or nought for `SURFACE_NO_NORMAL`. Selected and not
    /// branched: every tap of the cascade asks, and the lanes of a warp land on both.
    RTX_SHADER vec3 unpackSurfaceNormal(float packed)
    {
        const uint code = uint(max(packed, 0.0f));
        const vec3 unit = octahedralFromCode(code & SURFACE_NORMAL_AXIS_MASK, code >> SURFACE_NORMAL_AXIS_BITS,
            SURFACE_NORMAL_STEPS, SURFACE_NORMAL_STEP);
        return packed >= 0.0f ? unit : vec3(0.0f, 0.0f, 0.0f);
    }

    /// The surface channel's distance with the arms' flag in its sign — whether the trace drew the
    /// pixel on an arm, whose eye every pass that rebuilds the pixel's ray casts it from again.
    /// **In the sign, because a distance never spends it**, and here because the surface channel is
    /// what every such pass reads at each tap already. A float keeps the sign of nought as well.
    RTX_SHADER float packSurfaceDistance(float distance, bool arms)
    {
        return arms ? -distance : distance;
    }

    /// The distance `packSurfaceDistance` packed.
    RTX_SHADER float surfaceDistance(float packed)
    {
        return abs(packed);
    }

    /// How far `CHANNEL_LAMPED_SHARE` reaches in a frame where a surface can have a lobe
    /// (`VisibilityConstants::mLobed`): from one down to one less this.
    ///
    /// **Below nought, because a share drawn with a highlight is**: a lamp is drawn by its diffuse light and its
    /// highlight together, so one the draw found stopped, that carries `r` times the diffuse light its odds say,
    /// takes `r` off the share, and the mean over the draws is the share that got through, exactly while `r` is no
    /// more than this. Fifteen holds a lamp drawn beside a highlight fourteen times the light the lamps spread, which
    /// is `F0 / (4 alpha² albedo)` at a lobe's middle: a perceptual roughness of 0.24 on a dielectric of an albedo of
    /// 0.22. A sharper one's few pixels keep a little of the light a lamp behind something would add. **A divisor of
    /// 65535, so nought is a step of the unorm** as one is, and a shadow stays black.
    ///
    /// **One scale a frame and not a pixel's own**: the shadow denoiser averages a pixel's share with its neighbours',
    /// and what a highlight's pixel kept in a scale of its own its neighbours read by theirs, which lit a lone lamp's
    /// shadow around where its highlight would stand.
    const float LAMPED_SHARE_SPAN = 15.0f;

    /// The lamps' share as its channel and the shadow denoiser hold it, in `[0, 1]`, and back.
    ///
    /// @param lobed whether a surface of the frame can have a lobe. Where none can the share is its own.
    RTX_SHADER float packLampedShare(float share, bool lobed)
    {
        return lobed ? (share + (LAMPED_SHARE_SPAN - 1.0f)) / LAMPED_SHARE_SPAN : share;
    }

    RTX_SHADER float unpackLampedShare(float held, bool lobed)
    {
        return lobed ? 1.0f - (1.0f - held) * LAMPED_SHARE_SPAN : held;
    }

    /// A shadow channel's alpha: `penumbra`, never below nought, with `open` in its sign — clear where
    /// the ray got through. A closed ray at a radius of nought is `-0.0`, which every store of a half
    /// keeps.
    RTX_SHADER float packShadowAlpha(bool open, float penumbra)
    {
        return open ? penumbra : -penumbra;
    }

    /// The penumbra `packShadowAlpha` packed.
    RTX_SHADER float shadowPenumbra(float alpha)
    {
        return abs(alpha);
    }

#ifdef RTX_HOST
}
#endif

// What the shading language reads and the host does not, for the reason `RTX_SHADER` gives.
#ifndef RTX_HOST

/// Whether the pixel whose packed distance this is was drawn on an arm — `packSurfaceDistance`.
bool surfaceOnArms(float packed)
{
    return (floatBitsToUint(packed) & 0x80000000u) != 0u;
}

/// Whether the ray whose shadow alpha this is got through — `packShadowAlpha`.
bool shadowOpen(float alpha)
{
    return (floatBitsToUint(alpha) & 0x80000000u) == 0u;
}

/// The eye the trace cast a pixel's ray from: the arms' where it drew the pixel on an arm, the
/// world's everywhere else. Asked by every pass that rebuilds a pixel's ray, so no two of them can
/// rebuild it through different eyes.
///
/// **The world's eye with the arms' plane and pixel's angle selected into it**, the seven numbers the two eyes
/// differ by (`Rtx::cameraAtFieldOfView`), and not one of two cameras whole: a filter rebuilds a ray a tap, and a
/// camera selected whole was nineteen selects a tap and both cameras live through its taps, a tier of registers
/// on AMD's drivers for the accumulator, the wavelet's narrow levels and the layers' filters
/// (`docs/research/2026-12-01-history-gathers.md`). The trace selects its eye whole (`eyeOf`): its eye changes
/// along a pixel's walk, and what no longer depended on which eye was hoisted over the walk and held through it.
///
/// @param packed the pixel's distance as the surface channel holds it.
Camera eyeOfPixel(float packed, Eyes eyes)
{
    const bool arms = surfaceOnArms(packed);
    Camera eye = eyes.mWorld;
    eye.mBasis.mRight = arms ? eyes.mArms.mBasis.mRight : eye.mBasis.mRight;
    eye.mBasis.mUp = arms ? eyes.mArms.mBasis.mUp : eye.mBasis.mUp;
    eye.mSpreadAngle = arms ? eyes.mArms.mSpreadAngle : eye.mSpreadAngle;
    return eye;
}

#endif

#endif
