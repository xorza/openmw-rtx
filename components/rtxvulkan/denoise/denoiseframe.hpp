#pragma once

#include <span>

#include <components/rtx/frame/reconstruction.hpp>
#include <components/rtx/shaders/scene.h>
#include <components/rtx/shaders/visibility.h>
#include <components/rtxvulkan/device/memory/buffer.hpp>
#include <components/rtxvulkan/shaders/shared/accumulate.h>

namespace Rtx
{
    /// What one frame hands every denoising pass beside the images.
    struct DenoiseFrame
    {
        /// What the trace sampled: both eyes and the previous frame's basis.
        const Shaders::VisibilityConstants& mSampled;

        /// `Reconstruction::mFilters`: how the bounce is filtered past the wavelet.
        FilterSwitches mFilters;

        /// The number of the frame the histories were written in (`TemporalTurns::Step`).
        std::uint32_t mWrittenBefore{};

        /// The longest history the accumulator keeps this frame, in frames, and the longest the glossy and the
        /// pane filters keep (`Rtx::HistoryLength`).
        float mHistoryFrames{};
        float mLayerHistoryFrames{};

        /// The lamps that changed since the frame the histories were written in (`Rtx::LampChanges`), none where
        /// the run asked for the A/B without them (`FilterSwitches::mLampMotion`).
        std::span<const Shaders::GpuLampChange> mLampChanges;

        /// What the frame before was shown at, one float (`DisplayChain::getFrameExposure`).
        const Buffer& mExposure;

        /// What every temporal filter's history is handed this frame, from the one place each
        /// field has: `fresh` where the history holds nothing to reuse.
        Shaders::HistoryConstants history(bool fresh) const
        {
            return Shaders::HistoryConstants{
                .mEyes = mSampled.mEyes,
                .mReset = fresh ? 1u : 0u,
                .mPreviousJitter = mSampled.mPreviousJitter,
                .mPrevious = mSampled.mPrevious,
                .mArmsSpread = mSampled.mArmsSpread,
                .mFrame = mSampled.mFrame,
                .mPreviousFrame = mWrittenBefore,
            };
        }
    };
}
