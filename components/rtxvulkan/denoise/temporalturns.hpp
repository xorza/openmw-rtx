#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>

namespace Rtx
{
    /// The temporal filters a chain keeps a history for, in the order a frame runs them.
    ///
    /// **The accumulator's is the surface's history and its mean of the bounce**, which every frame
    /// the denoisers run on keeps: the shadow denoiser and the glossy filter read the surface.
    ///
    /// **The shadow denoiser twice**, a history for the sky's field and one for the lamps': a frame
    /// may have either source alone.
    ///
    /// **The fill a flag of its own, and no images**: it stands in the accumulator's, which hold its
    /// count alone on a frame with no bounce. The accumulator keeps running through such a frame, and a
    /// bounce traced after one has a mean with no fill to read (`Step::accumulatorFresh`).
    ///
    /// **The lamps' shadow is held by whether a surface can have a lobe** (`packLampedShare`), which is when the glossy
    /// filter runs: a frame on which that one starts or stops reads no history of it.
    enum class Temporal : std::uint8_t
    {
        Accumulate,
        SkyShadow,
        LampShadow,
        Specular,
        Pane,
        Fill,
    };

    inline constexpr std::size_t sTemporals = static_cast<std::size_t>(Temporal::Fill) + 1;

    /// One flag a temporal filter, indexed by `Temporal`.
    struct TemporalFlags
    {
        std::array<bool, sTemporals> mFlags{};

        bool operator[](const Temporal filter) const { return mFlags[static_cast<std::size_t>(filter)]; }
        bool& operator[](const Temporal filter) { return mFlags[static_cast<std::size_t>(filter)]; }
    };

    /// Which half of every pair a frame reads and which it writes, and which histories hold nothing.
    ///
    /// **One parity for every history of a chain.** A filter that does not run on a frame is fresh
    /// the next time it runs, so which half it then reads does not matter: it reads none.
    ///
    /// No device, so a test reads every answer off it.
    class TemporalTurns
    {
    public:
        TemporalTurns() { reset(); }

        /// What one frame takes of the pairs.
        struct Step
        {
            /// The half the last frame wrote, which this one reads, and the half this one writes.
            std::size_t mBefore = 0;
            std::size_t mNow = 1;

            /// Which filters run this frame, and which of them have no history to read: the first
            /// run after a construction, a `reset`, or a frame the filter did not run on, and the lamps' shadow where
            /// the glossy filter ran on one of this frame and the last alone.
            TemporalFlags mRuns;
            TemporalFlags mFresh;

            /// The number of the frame that wrote the half this one reads, and so the fields it was
            /// stored in (`fieldSwapOf`); this frame's own where nothing wrote it yet.
            std::uint32_t mWrittenBefore = 0;

            /// Whether the accumulator reads no history: its own holds nothing, or the fill it would
            /// read beside it does.
            bool accumulatorFresh() const
            {
                return mFresh[Temporal::Accumulate] || (mRuns[Temporal::Fill] && mFresh[Temporal::Fill]);
            }
        };

        /// Turns to the other half for the frame being recorded, number `frame`, on which `runs` run.
        Step next(const TemporalFlags& runs, const std::uint32_t frame)
        {
            const bool lobedBefore = !mFresh[Temporal::Specular];
            if (lobedBefore != runs[Temporal::Specular])
                mFresh[Temporal::LampShadow] = true;

            const Step step{ .mBefore = mNow,
                .mNow = 1 - mNow,
                .mRuns = runs,
                .mFresh = mFresh,
                .mWrittenBefore = mWritten.value_or(frame) };
            mNow = step.mNow;
            mWritten = frame;
            for (std::size_t at = 0; at < sTemporals; ++at)
                mFresh.mFlags[at] = !runs.mFlags[at];
            return step;
        }

        /// Says every history is worthless, until each next runs.
        void reset() { mFresh.mFlags.fill(true); }

    private:
        std::size_t mNow = 0;
        TemporalFlags mFresh;

        /// The number of the last frame turned, nothing before the first.
        std::optional<std::uint32_t> mWritten;
    };
}
