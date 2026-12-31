#pragma once

#include <algorithm>
#include <cstdint>

#include <components/rtx/base/frameextents.hpp>
#include <components/upscaling/upscaling.hpp>

namespace Rtx {
/// Whether the trace writes `CHANNEL_UPSCALE_MASKS`: what the upscaler that runs reads, which the
/// trace's kernels are specialized on rather than branching on it per pixel.
enum class UpscaleMasks {
    Skipped,
    Written,
};

/// Where the near plane of the reversed, infinite depth both upscalers are handed stands, in
/// world units. A reversed float depth is precise in proportion at every distance, so the choice
/// moves no precision; a surface nearer than it reads as standing on it, which
/// `fsrcallbacks.glsl` and `rrguides.comp` clamp to.
inline constexpr float sUpscaleNear = 1.0f;

/// What the upscaler that runs takes from the trace: a frame the renderer's own filter put
/// together, as FSR does, or the noisy light it filters itself, as a denoising upscaler does.
/// **A capability and not a vendor**: the backend's upscaler answers it, and the core decides
/// everything that follows from it (`Reconstruction::resolve`).
enum class UpscalerInput {
    Filtered,
    Noisy,
};

/// Whether the renderer's own filter can run under `mode` beside an upscaler that takes `input`:
/// wherever nothing upscales, and under an upscaler that takes a filtered frame. **The one rule
/// both a frame's filter and the chain's history are read off**, so a frame cannot ask the filter
/// of a chain that keeps no history for it.
constexpr bool rendererFilters(const Upscaling::Upscale mode, const UpscalerInput input) {
    return !Upscaling::upscales(mode) || input == UpscalerInput::Filtered;
}

/// What the output is divided by to give the extent a frame is traced at, per axis: FSR 3.1's
/// fixed ratios (`ffxFsr3UpscalerGetUpscaleRatioFromQualityMode`) — 3, 2, 1.7 and 1.5 from ultra
/// performance to quality, and one where every pixel is traced, natively or with no upscaler.
///
/// **FSR's arithmetic, stated in the core**, because FSR's sizes are arithmetic: a table a
/// backend answered was a question a test needed a device for. DLSS's are NGX's to give, and
/// the backend asks them (`Upscaler::extentsFor`).
constexpr float upscaleRatio(Upscaling::Upscale mode) {
    switch (mode) {
        case Upscaling::Upscale::UltraPerformance:
            return 3.0f;
        case Upscaling::Upscale::Performance:
            return 2.0f;
        case Upscaling::Upscale::Balanced:
            return 1.7f;
        case Upscaling::Upscale::Quality:
            return 1.5f;
        case Upscaling::Upscale::Off:
        case Upscaling::Upscale::Native:
            break;
    }

    return 1.0f;
}

/// **The smallest side a frame is shown at**: the one every mode traces a pixel or more of, the
/// largest ratio rounded up. A side under it truncates to a traced extent of nought, which no
/// image can be made at.
inline constexpr std::uint32_t sSmallestFrameSide = [] {
    float largest = 1.0f;
    for (const Upscaling::Upscale mode : Upscaling::sUpscaleMenu) {
        largest = std::max(largest, upscaleRatio(mode));
    }
    const auto whole = static_cast<std::uint32_t>(largest);
    return static_cast<float>(whole) < largest ? whole + 1 : whole;
}();

/// What a frame shown at `outputWidth` by `outputHeight` is traced at under `mode`: each axis the
/// output over `upscaleRatio`, truncated, in floats — `ffxFsr3UpscalerGetRenderResolutionFromQualityMode`
/// to the bit, so the extent FSR was written against is the one it is handed.
FrameExtents extentsFor(std::uint32_t outputWidth, std::uint32_t outputHeight, Upscaling::Upscale mode);

/// How many jitter phases the reconstruction cycles through before a pixel's samples repeat:
/// `8 * (output / render)²`, truncated — `ffxFsr3UpscalerGetJitterPhaseCount`. Eight at native,
/// eighteen at quality: enough phases that every output pixel is sampled at eight places.
std::uint32_t jitterPhasesFor(std::uint32_t renderWidth, std::uint32_t outputWidth);
} // namespace Rtx
