#pragma once

#include <cstdint>

#include <components/rtx/shaders/look.h>

namespace Rtx
{
    /// How many frames a history keeps, from a span of time (`Shaders::ACCUMULATE_SECONDS` for the bounce's,
    /// `Shaders::LAYER_HISTORY_SECONDS` for the glossy and the pane filters'): NRD's `GetMaxAccumulatedFrameNum`,
    /// over the frame time NRD smooths for it — a low pass of 0.2 seconds, so a stutter of a frame or two does
    /// not cut every history short and leave it to grow back.
    class HistoryLength
    {
    public:
        /// Takes a frame traced `sinceLast` seconds after the one before, nought where nothing was traced before
        /// it or no clock measured it.
        void advance(float sinceLast);

        /// How many frames a history `seconds` long keeps at the smoothed frame time: at least one.
        float framesIn(float seconds) const;

        /// The same for a layer's history (`Shaders::LAYER_HISTORY_SECONDS` unless a run names another), which
        /// keeps `Shaders::ACCUMULATE_FRAMES` at the most.
        float layerFramesIn(float seconds) const;

    private:
        /// The smoothed frame time, at `ACCUMULATE_REFERENCE_RATE` until a clock measured one.
        float mFrameSeconds = 1.0f / Shaders::ACCUMULATE_REFERENCE_RATE;
    };
}
