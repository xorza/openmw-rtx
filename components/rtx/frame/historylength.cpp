#include "historylength.hpp"

#include <algorithm>
#include <cassert>
#include <cmath>

namespace Rtx
{
    void HistoryLength::advance(const float sinceLast)
    {
        assert(sinceLast >= 0.0f);

        // NRD's low pass: the previous frame rate times its time constant is how many frames the step is spread
        // over, so the smoothing spans 0.2 seconds at any rate.
        if (sinceLast > 0.0f)
        {
            const float spread = 0.2f / mFrameSeconds;
            mFrameSeconds += (sinceLast - mFrameSeconds) / (1.0f + spread);
        }
    }

    float HistoryLength::framesIn(const float seconds) const
    {
        assert(seconds > 0.0f);
        return std::max(std::floor(seconds / mFrameSeconds + 0.5f), 1.0f);
    }

    float HistoryLength::layerFramesIn(const float seconds) const
    {
        return std::min(framesIn(seconds), Shaders::ACCUMULATE_FRAMES);
    }
}
