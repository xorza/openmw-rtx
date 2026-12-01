#include "tracesubject.hpp"

#include <cmath>

#include <components/rtx/scene/lightgrid.hpp>
#include <components/rtx/shaders/scene.h>
#include <components/rtxvulkan/scene/devicescene.hpp>
#include <components/rtxvulkan/scene/scenebuffers.hpp>

namespace Rtx
{
    TraceSubject subjectOf(const SubjectParts& parts)
    {
        const DeviceScene& held = parts.mScene;
        return TraceSubject{
            .mScene = held,
            .mMedia = parts.mMedia,
            .mCounts = parts.mCounts,
            .mSunGlare = parts.mSunGlare,
            .mDrawsSprites = (parts.mCamera.mRayMask & Shaders::MASK_PARTICLE) != 0,
            .mSea = held.getCounts().mWater > 0 || !std::isinf(parts.mCamera.mWaterLevel),
            .mMapped = held.getCounts().mMapped > 0,
            .mRelief = parts.mSampling.mRelief && held.getCounts().mRelief > 0,
            .mSeenThrough = held.getCounts().mSeenThrough > 0,
            .mLamps = held.getBuffers().getLightGrid().getLightCount() > 0,
        };
    }
}
