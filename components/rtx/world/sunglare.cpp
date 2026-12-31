#include "sunglare.hpp"

#include <algorithm>
#include <cmath>

#include <glm/geometric.hpp>

namespace Rtx {
float SunGlare::amountFor(const Shaders::VisibilityConstants& frame) const {
    if (mFade <= 0.0f || mFader.mAngleMax <= 0.0f) {
        return 0.0f;
    }

    // `getAngleToSunInRadians`: the eye's own forward against the sun's, both unit. Clamped
    // before the arc cosine, which a dot a rounding past one would hand a NaN.
    const glm::vec3 forward = frame.mEyes.mWorld.mBasis.mForward;
    const glm::vec3 sun = frame.mSun.mDirection;
    const float cosine
        = std::clamp(glm::dot(forward, sun) / std::max(glm::length(forward) * glm::length(sun), 1.0e-6f), -1.0f, 1.0f);
    const float angle = std::acos(cosine);

    return mFader.mMax * mFade * mFader.atAngle(angle);
}
} // namespace Rtx
