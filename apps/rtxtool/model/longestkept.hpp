#pragma once

#include <algorithm>
#include <array>
#include <concepts>
#include <cstddef>
#include <span>
#include <utility>

namespace RtxTool
{
    template <class Frame>
    concept TimedFrame = std::default_initializable<Frame> && requires(const Frame& frame) {
        { frame.getFrameMs() } -> std::convertible_to<double>;
    };

    /// **The `Most` longest frames offered, longest first**, one as long as another behind the one offered before it.
    template <TimedFrame Frame, std::size_t Most>
    class LongestKept
    {
    public:
        /// Whether a frame of `ms` would be kept: asked first, so a frame that is not builds nothing.
        bool keeps(const double ms) const { return mCount < Most || ms > mKept[Most - 1].getFrameMs(); }

        /// Keeps `frame` where it is among the longest so far, and lets the shortest kept go once `Most` stand.
        void offer(Frame frame)
        {
            if (!keeps(frame.getFrameMs()))
                return;

            std::size_t at = std::min(mCount, Most - 1);
            for (; at > 0 && mKept[at - 1].getFrameMs() < frame.getFrameMs(); --at)
                mKept[at] = std::move(mKept[at - 1]);
            mKept[at] = std::move(frame);
            mCount = std::min(mCount + 1, Most);
        }

        std::span<const Frame> get() const { return std::span(mKept).first(mCount); }

    private:
        std::array<Frame, Most> mKept{};
        std::size_t mCount = 0;
    };
}
