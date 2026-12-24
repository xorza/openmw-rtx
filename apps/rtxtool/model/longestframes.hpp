#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

#include <components/rtx/renderer/framespend.hpp>

#include "longestkept.hpp"

namespace RtxTool
{
    /// One of `LongestFrames`: how long it took, when it ended, where it was seen and the stretches it was made of.
    struct LongestFrame
    {
        double mMs = 0.0;
        std::int64_t mEndNs = 0;
        std::uint32_t mFrame = 0;
        std::string mLeg;
        std::string mStretches;

        double getFrameMs() const { return mMs; }
    };

    /// **A run's longest frames, each with when it ended on the monotonic clock**: `CLOCK_MONOTONIC`, which
    /// `std::chrono::steady_clock` reads on Linux and `perf record -k CLOCK_MONOTONIC` stamps its samples by, so a
    /// profile recorded beside the run is cut to each frame. A frame that is not among the `sKept` longest builds no
    /// string.
    class LongestFrames
    {
    public:
        static constexpr std::size_t sKept = 32;

        /// Where a frame offered was seen: its leg, its count in the leg, and when it ended.
        struct Seen
        {
            std::string_view mLeg;
            std::uint32_t mFrame = 0;
            std::int64_t mEndNs = 0;
        };

        /// Keeps the frame `spend` closed, seen as `seen`, where it is among the `sKept` longest so far.
        void offer(const Rtx::FrameSpend& spend, const Seen& seen);

        /// The frames kept, longest first, a line each: its time, its leg and count, the second it ended and the
        /// stretches it was made of; nothing where none was offered.
        std::string describe() const;

    private:
        LongestKept<LongestFrame, sKept> mKept;
    };
}
