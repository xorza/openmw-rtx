#include "placefigures.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>

#include <components/rtx/renderer/framespend.hpp>

namespace RtxTool
{
    void Arrivals::add(const std::uint32_t arrivedMeshes, const Rtx::FrameSpend& spend)
    {
        const double frameMs = spend.at(Rtx::Timing::Frame);
        if (arrivedMeshes > 0)
        {
            ++mFrames;
            mMeshes += arrivedMeshes;
            mSumMs += frameMs;
            mWorstMs = std::max(mWorstMs, frameMs);
        }

        // Kept longest first, so the shortest kept is the one a longer frame pushes out.
        std::size_t at = mWorstCount;
        while (at > 0 && mWorst[at - 1].getFrameMs() < frameMs)
            --at;
        if (at >= sKept)
            return;

        for (std::size_t behind = std::min(mWorstCount, sKept - 1); behind > at; --behind)
            mWorst[behind] = mWorst[behind - 1];
        mWorst[at] = WorstFrame{ .mArrivedMeshes = arrivedMeshes, .mSpend = spend };
        mWorstCount = std::min(mWorstCount + 1, sKept);
    }
}
