#pragma once

#include <cstdint>
#include <optional>

#include <components/rtx/options/frameextents.hpp>
#include <components/rtx/options/upscale.hpp>

#include "exposurerule.hpp"
#include "reconstruction.hpp"
#include "surfaceview.hpp"

namespace Rtx
{
    /// How wide the radiance the trace writes is stored: `direct`, `indirect`, `sunlit`, `specular` and the
    /// composite's own frame.
    ///
    /// **Full floats where a reference sums them, and half floats where a frame is shown.** A reference is a
    /// sum of a thousand frames, and rounding every term before adding only averages away if the error is
    /// random, which it is not: in halves the converged mean of a flat surface comes out low by more than a
    /// test's tolerance. A shown frame is never summed, and a half carries the peak linear radiance of this
    /// game (under nine) at a step finer than the display's, where the full width costs sixteen bytes a
    /// pixel written three times and read six a frame.
    enum class RadianceWidth
    {
        Shown,
        Summed,
    };

    /// Everything a run decides once about how the picture is made, in one bag for both hosts,
    /// handed to the backend inside `RendererOptions` and read there. A frame reads what the run
    /// was handed rather than asking the registry per knob per frame, and only a menu moves it
    /// afterwards: `Renderer::setUpscale` changes `mUpscale`, which `getProfile` then answers.
    struct RenderProfile
    {
        /// What the upscaler is built with, decided once per set of targets: whether one runs, and
        /// at what quality. `Off` wherever `mUpscaler` is, and a menu moves it under an upscaler alone.
        Upscale mUpscale = Upscale::Off;

        /// Which upscaler the renderer is made with, or none, fixed for its life. A harness's profile
        /// that says nothing asks for FSR, so a measured picture does not change with the card it was
        /// measured on; a played session takes its value from `[RTX] upscaler`.
        UpscalerChoice mUpscaler = UpscalerChoice::Fsr;

        /// What every frame asks of the reconstruction, before the upscaler has its say —
        /// `Reconstruction::resolve` is the rule. Jitter is off unless something puts the frames
        /// back together; the filter is off for a reference, because a thousand filtered frames
        /// converge on the filter's opinion. A frame may ask otherwise (`FrameOptions`).
        ReconstructionRequest mReconstruction{};

        /// How many times longer than it is wide a footprint the eye's texture reads may filter
        /// along: the player's `[General] anisotropy`, held to what the device takes. One or less
        /// reads every footprint at the level of its long axis, which is what a profile that says
        /// nothing asks — the level a cone names is then the level read, and a test can measure it.
        std::uint32_t mAnisotropy = 1;

        /// The player's `[Video] gamma`, which the frame's picture is raised to one over
        /// (`ToneConstants::mInverseGamma`). One leaves the picture as the curve wrote it, which is
        /// what a profile that says nothing asks, and so what a measured run draws whatever the
        /// player chose.
        float mGamma = 1.0f;

        /// Whether the frame is shown in HDR where the window's display takes it, the player's `[RTX] hdr`. Off for
        /// a profile that says nothing, so what a measured run draws never depends on the desktop it ran on.
        bool mHdr = false;

        /// Whether the display curve dithers the frame before its eight-bit store
        /// (`ToneConstants::mDitherStep`), which a player's frame does. Off where a test reads the
        /// curve's bytes exactly, as it fixes the exposure: a dithered byte is the curve's only to
        /// within a step. A frame may ask otherwise (`FrameOptions`).
        bool mDither = true;

        /// Whether an environment map's sheet is part of the colour the light falls on, as
        /// `[Shaders] apply lighting to environment maps` asks the rasterizer, rather than light of
        /// its own past it — `VisibilityConstants::mLitEnvironmentMaps`. Off, the setting's default.
        bool mLitEnvironmentMaps = false;

        /// What every pixel is painted with: the light, or a surface input for a picture of the
        /// maps themselves.
        SurfaceView mShow = SurfaceView::Shaded;

        /// What to scale the frame by before the display curve. A picture wants it measured, and a
        /// reference wants it held still. A frame may ask otherwise, like `mReconstruction`.
        ExposureRule mExposure{};

        /// How long to hold the queue after every frame's trace, in milliseconds, or nought to hold it not at
        /// all. A held queue keeps the device that far behind the host, so every frame is recorded over a
        /// frame still running: a hazard that needs the overlap then shows on the first frame of every run.
        /// `check` sets it, and so does the second leg of `repeat`; what the hold came to is the zone
        /// `FrameZone::Stress` of the frame's report, which the run's `QueueHeld` check reads back.
        double mStressOverlapMs = 0.0;

        /// Whether the trace keeps its kernels — the stages' dispatches and the fog's scatter
        /// launch — per tuple of the frame's facts — the sea, the maps and a relief,
        /// `TraceTuple` — or one of each that carries every case. The picture is the same
        /// either way, by the argument `lib/variants.glsl` makes; what differs is the trace's time
        /// in a room and how many kernels the driver compiles, a set a tuple against one set. Off
        /// is the harness's `--variants=false` and not a setting.
        bool mSpecializeKernels = true;

        /// How wide the radiance channels are stored, which `RadianceWidth` says is a question of
        /// whether a run sums its frames or shows them. The reference's width unless a run says
        /// it only shows its frames, so that a run that forgot to say is exact rather than fast.
        RadianceWidth mRadianceWidth = RadianceWidth::Summed;

        /// What reconstructs a frame traced now, asked `asked` by its options or the profile's own
        /// where it asks nothing, at `extents` — `Reconstruction::resolve`. **Resolved once, when
        /// the frame is traced, and carried by its result**, by every backend: a frame collected
        /// after a menu moved the profile reports what it was traced under.
        ///
        /// @param input what the upscaler the backend resolved `mUpscaler` to takes.
        Reconstruction reconstructionFor(const UpscalerInput input, const std::optional<ReconstructionRequest>& asked,
            const FrameExtents& extents) const
        {
            return Reconstruction::resolve(mUpscale, input, asked.value_or(mReconstruction), extents);
        }
    };
}
