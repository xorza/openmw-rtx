#pragma once

#include <array>
#include <cassert>
#include <cmath>
#include <cstdint>
#include <optional>
#include <string_view>
#include <utility>

#include <components/rtx/options/frameextents.hpp>
#include <components/rtx/options/namedenum.hpp>
#include <components/rtx/options/upscale.hpp>
#include <components/rtx/shaders/gbuffer.h>
#include <components/rtx/shaders/look.h>

namespace Rtx
{
    /// Where the trace's per-pixel draws come from — the shadow ray's place on the source, the
    /// bounce's direction, the fog's and the water's — as against the reservoirs, which step a
    /// hashed counter whichever this says.
    enum class NoiseSource
    {
        /// The blue-noise tile turned by the golden ratio each frame: an arrangement across the
        /// screen, which is what makes one sample per pixel filter well. `Rtx::sBlueNoise` says why
        /// the wavelet wants it.
        BlueNoiseTile,

        /// A hashed counter seeded by the pixel, the frame and the stream: independent draws with
        /// no arrangement at all, for the A/B against the tile. Named by a run and never chosen by
        /// `resolve`: under Ray Reconstruction too, which NVIDIA's guide says assumes independent
        /// samples (DLSS-RR Integration Guide, 3.5), the tile's frame was the less noisy
        /// (`research/2026-11-11-ray-reconstruction-against-super-resolution.md`).
        WhiteHash,
    };

    /// Who takes the noise out of the light a frame traced.
    enum class LightFilter
    {
        /// Nobody: the raw light, which a converged reference is built from, because a thousand
        /// filtered frames converge on the filter's opinion rather than on the truth.
        None,

        /// The renderer's own: the temporal filters and the wavelet over the bounce (`DenoisePasses`).
        Renderer,

        /// The upscaler, which takes the noisy frame and both denoises and upscales it
        /// (`UpscalerInput::Noisy`).
        Upscaler,
    };

    /// How a `LightFilter` is spelled in a report and a record.
    inline constexpr NamedEnum sLightFilterNames{ std::array{
        std::pair{ LightFilter::None, std::string_view("off") },
        std::pair{ LightFilter::Renderer, std::string_view("renderer") },
        std::pair{ LightFilter::Upscaler, std::string_view("upscaler") },
    } };

    /// How a `NoiseSource` is spelled on a command line and in a report.
    inline constexpr NamedEnum sNoiseSourceNames{ std::array{
        std::pair{ NoiseSource::BlueNoiseTile, std::string_view("blue-noise") },
        std::pair{ NoiseSource::WhiteHash, std::string_view("white-hash") },
    } };

    /// How the trace draws, which a run names for an A/B and a frame and a picture read alike:
    /// `ReconstructionRequest` asks them and `Reconstruction` carries them as asked.
    struct SamplingSwitches
    {
        /// The share of a pixel's light under which a source is never drawn for its shadow bit
        /// (`Shaders::SHADOW_DRAW_FLOOR`), which a run names for the A/B.
        float mShadowFloor = Shaders::SHADOW_DRAW_FLOOR;

        /// How many lamp candidates a point that composes its light draws (`Shaders::LAMP_CANDIDATES`),
        /// nought for every lamp, which a run names for the A/B.
        std::uint32_t mLampCandidates = Shaders::LAMP_CANDIDATES;

        /// Whether the eye's surface traces a bounce at all, the player's `[RTX] indirect lighting`.
        /// Off, the record's ambient stands on the surface and `mBounceRays` says nothing.
        bool mIndirect = true;

        /// How many bounce rays the eye's surface traces, from one to `Shaders::MAX_BOUNCE_RAYS`: the
        /// player's `[RTX] bounce rays` in the world's frame, which a run names for the A/B, and one in
        /// a picture's, whose `Reconstruction{}` takes the default.
        std::uint32_t mBounceRays = 1;

        /// Whether the trace marches a relief that spans more than one height (`HAS_RELIEF`), or shifts it
        /// once as the rasterizer does. On unless a run names it off, which is the A/B, and the one false a
        /// specialization takes that is not the scene's answer: no game frame states it, and a run of the
        /// full tuple's kernels alone, which march it, refuses it.
        bool mRelief = true;

        /// Whether a split water pixel is blended half with its four split neighbours, which followed
        /// the other path (Quake II RTX's interleave), or stands on its own path at twice its share.
        /// On unless a run names it off, which is the A/B: the blend correlates neighbours, which an
        /// upscaler that filters the light itself counts against its samples (the same guide, 3.5).
        bool mWaterInterleave = true;

        bool operator==(const SamplingSwitches& other) const = default;
    };

    /// How the bounce is filtered past the wavelet, which a run names for an A/B: each read only
    /// where the bounce is filtered, and each at its default where nothing named it.
    struct FilterSwitches
    {
        /// Whether the accumulator holds its slow mean to its fast one (`accumulateclamp.comp`), so a
        /// change of the light on a surface that did not move is followed and not dragged. On unless
        /// a run names it off, which is the A/B.
        bool mAntilag = true;

        /// Whether the wavelet's first level rebuilds a history of a few frames from the surface
        /// around it (`ACCUMULATE_FIX_FRAMES`), so a surface the eye uncovers shows the light beside
        /// it and not one bounce spread into blotches. On unless a run names it off, which is the A/B.
        bool mHistoryFix = true;

        /// Whether a surface the previous frame did not see takes the accumulator's history along the
        /// motion of the occluder that hid it (Zeng et al. 2021's dual motion vector), so what the eye
        /// uncovers starts with the history of the surface beside it. On unless a run names it off,
        /// which is the A/B.
        bool mDualMotion = true;

        /// Whether the accumulator holds each sample of the bounce under a ceiling the exposure sets
        /// (`ACCUMULATE_FIREFLY_CEILING`), and a short history of it under the fast means around it
        /// (`ACCUMULATE_RING_FRAMES`), so a bounce that found a small bright thing is not a speck or a
        /// blotch the size of a leaf. On unless a run names it off, which is the A/B. What it costs is the
        /// light of a glow the bounce finds rarely, which it drops for good (the glow-lit chamber's bias
        /// 2.60 against 1.90 under the ring alone).
        bool mAntiFirefly = true;

        /// Whether the accumulator drops its history where a lamp that moved, came or went changed the light
        /// (`Rtx::LampChanges`), so the bounce follows a lamp carried through a room and is not dragged behind
        /// it. On unless a run names it off, which is the A/B.
        bool mLampMotion = true;

        /// The longest history the accumulator keeps of the bounce, in seconds (`ACCUMULATE_SECONDS`), which a
        /// run names for the A/B.
        float mHistorySeconds = Shaders::ACCUMULATE_SECONDS;

        /// The longest history the glossy and the pane filters keep, in seconds (`LAYER_HISTORY_SECONDS`) and at
        /// most `ACCUMULATE_FRAMES`, which a run names for the A/B.
        float mLayerHistorySeconds = Shaders::LAYER_HISTORY_SECONDS;

        bool operator==(const FilterSwitches& other) const = default;
    };

    /// Every filter switch off: a picture's, which has no previous frame to hold a history to.
    inline const FilterSwitches sNoFilterSwitches{
        .mAntilag = false, .mHistoryFix = false, .mDualMotion = false, .mAntiFirefly = false, .mLampMotion = false
    };

    /// What a frame asks of the reconstruction, before the upscaler has its say.
    struct ReconstructionRequest
    {
        /// Whether the light was wanted filtered, by whichever filter the reconstruction has
        /// (`Reconstruction::mFilter`).
        bool mDenoise = true;

        /// Whether the primary ray was wanted moved inside its pixel.
        bool mJitter = false;

        /// What is added to the texture level bias past the ratio the upscaler sets, in levels,
        /// which a run walks on a sign and a book. Nought is the ratio alone. Without an upscaler
        /// the ratio is nought and this is the whole of the bias, which is what lets a test and an
        /// A/B read a level off the unupscaled path.
        float mLevelEpsilon = 0.0f;

        /// Where the trace's draws come from: the tile, unless a run names the other, which is the
        /// A/B.
        NoiseSource mNoise = NoiseSource::BlueNoiseTile;

        /// Whether a world's frame meets a soft edge's texels under the cut by their alpha, which a
        /// run names for the A/B, or nothing for what the filter wants (`Reconstruction::resolve`).
        std::optional<bool> mSoftEdgeDither = std::nullopt;

        SamplingSwitches mSampling{};
        FilterSwitches mFilters{};

        /// This request with no filter, every frame a draw of its own, and each switch
        /// only the bounce's filters read at its default: what an unfiltered frame reads of it, so
        /// two requests whose unfiltered frames trace alike compare equal. An unfiltered frame runs
        /// none of the denoiser's passes, so nothing else reads those switches.
        ReconstructionRequest unfiltered() const
        {
            ReconstructionRequest plain = *this;
            plain.mDenoise = false;
            plain.mFilters = FilterSwitches{};
            return plain;
        }

        bool operator==(const ReconstructionRequest& other) const = default;
    };

    /// What actually reconstructs a frame, worked out once from what was asked of it, by a
    /// function of its inputs and nothing else: the renderer drives the frame from what this says
    /// and a report prints the same value.
    struct Reconstruction
    {
        /// Who took the noise out of the light, if anyone.
        LightFilter mFilter = LightFilter::None;

        /// What upscaled the frame: off wherever nothing did.
        Upscale mUpscale = Upscale::Off;

        /// Whether the primary ray moved inside its pixel this frame. Always under an upscaler:
        /// reconstruction across several frames of one sample point is reconstruction from one
        /// sample.
        bool mJitter = false;

        /// How many phases the jitter cycles through before it repeats, `jitterPhasesFor`: what the
        /// upscaler's history is written against. Nought where nothing upscales, and under an
        /// upscaler that takes the noisy light, which asks for at least 32 positions and sees "no
        /// reason to limit the number of samples" (NVIDIA's DLSS-RR Integration Guide, 3.6): the
        /// sequence then runs on without a period.
        std::uint32_t mJitterPhases = 0;

        /// What every texture level is offset by, in levels: the shown pixel's cone is narrower than the
        /// traced one by the upscaler's ratio, so a level chosen for the traced pixel reads every texture that
        /// much coarser than the picture shows — `log2(render / display)`, plus the request's epsilon. Where
        /// nothing upscales the epsilon stands on its own.
        ///
        /// **The shown pixel's own level, and not FSR's guide's one finer** (`log2(render / display) - 1`).
        /// Against the truth that level was the sharper and the noisier: at quality the Seyda Neen shore's
        /// frame stood 0.92 from the reference blurred by 1.5 pixels and moved 0.60 from its own mean, and at
        /// the shown pixel's level 0.75 and 0.54; half a level coarser moved the noise down and the bias up.
        float mLevelBias = 0.0f;

        /// Where the trace's draws came from: the request's, and the tile for a picture.
        NoiseSource mNoise = NoiseSource::BlueNoiseTile;

        /// How the trace drew: the request's, and the defaults for a picture.
        SamplingSwitches mSampling{};

        /// How the bounce was filtered: the request's where the renderer's filter runs, which alone
        /// reads them, and none elsewhere — so two frames that differ only in a switch nothing read
        /// compare equal. None for a picture, where every pixel's history is one frame and none has
        /// a settled neighbour to borrow from.
        FilterSwitches mFilters = sNoFilterSwitches;

        /// Whether the eye meets a soft edge's texels under the cut by their alpha
        /// (`VisibilityConstants::mSoftEdgeDither`), a draw right only on average: a world's frame, which the
        /// eye, the upscaler and the filters each take over time, and not a picture, which would show it as
        /// stipple. **Not under an upscaler that filters the light itself**, unless a run names it: each
        /// frame's cut moved the guides it reads at a leaf's edge, and cut, the pond under the trees stood
        /// less noisy (`research/2026-11-11-ray-reconstruction-against-super-resolution.md`).
        bool mSoftEdgeDither = false;

        /// Whether an upscaler reconstructed the frame.
        bool upscaled() const { return upscales(mUpscale); }

        bool operator==(const Reconstruction& other) const = default;

        /// The whole of the rule, and the only copy of it. Under an upscaler that takes a filtered
        /// frame the renderer's filter runs as it runs without one; under an upscaler that takes the
        /// noisy light the upscaler is the filter (`rendererFilters`), and a frame asked unfiltered
        /// there is a contract the caller broke: the upscaler cannot run without filtering.
        ///
        /// @param input what the running upscaler takes, read only where `upscale` upscales.
        /// @param extents what the frame is traced at and shown at, read only under an upscaler
        ///        and only for its widths, since the pixels are square.
        static Reconstruction resolve(const Upscale upscale, const UpscalerInput input,
            const ReconstructionRequest& asked, const FrameExtents& extents)
        {
            const bool upscaled = upscales(upscale);
            const bool renderer = rendererFilters(upscale, input);
            assert((asked.mDenoise || renderer) && "an unfiltered frame under an upscaler that filters the light");

            const LightFilter filter = !asked.mDenoise ? LightFilter::None
                : renderer                             ? LightFilter::Renderer
                                                       : LightFilter::Upscaler;
            return Reconstruction{
                .mFilter = filter,
                .mUpscale = upscale,
                .mJitter = upscaled || asked.mJitter,
                .mJitterPhases = upscaled && input == UpscalerInput::Filtered
                    ? jitterPhasesFor(extents.mRenderWidth, extents.mOutputWidth)
                    : 0u,
                .mLevelBias = upscaled ? levelBiasOf(extents, asked.mLevelEpsilon) : asked.mLevelEpsilon,
                .mNoise = asked.mNoise,
                .mSampling = asked.mSampling,
                .mFilters = filter == LightFilter::Renderer ? asked.mFilters : sNoFilterSwitches,
                .mSoftEdgeDither = asked.mSoftEdgeDither.value_or(filter != LightFilter::Upscaler),
            };
        }

        /// What reconstructs a doll or a map tile: one frame with nothing before it and nothing to
        /// put it together across frames, so filtered by the renderer as a single frame is, with no
        /// jitter, the tile's noise, no level bias and no draw that is right only on average.
        static Reconstruction forPicture() { return Reconstruction{ .mFilter = LightFilter::Renderer }; }

    private:
        /// The ratio's levels, and the epsilon the request adds.
        static float levelBiasOf(const FrameExtents& extents, const float epsilon)
        {
            assert(extents.mRenderWidth > 0 && "an upscaler with no extents to bias by");
            assert(extents.mOutputWidth > 0 && "an upscaler with no extents to bias by");

            return std::log2(static_cast<float>(extents.mRenderWidth) / static_cast<float>(extents.mOutputWidth))
                + epsilon;
        }
    };
}
