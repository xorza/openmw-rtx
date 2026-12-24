#include "placefigures.hpp"

#include <algorithm>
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

        mWorst.offer(WorstFrame{ .mArrivedMeshes = arrivedMeshes, .mSpend = spend });
    }
}
