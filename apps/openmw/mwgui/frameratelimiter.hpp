#pragma once

#include <chrono>
#include <thread>

#include <components/common/vitals/threadvitals.hpp>

namespace MWGui {
class FrameRateLimiter {
public:
    template <class Rep, class Ratio>
    explicit FrameRateLimiter(
        std::chrono::duration<Rep, Ratio> maxFrameDuration,
        std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now()
    )
        : mMaxFrameDuration(std::chrono::duration_cast<std::chrono::steady_clock::duration>(maxFrameDuration))
        , mLastMeasurement(now)
        , mLastFrameDuration(0) {}

    std::chrono::steady_clock::duration getLastFrameDuration() const { return mLastFrameDuration; }

    void limit(std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now()) {
        const auto passed = now - mLastMeasurement;
        const auto left = mMaxFrameDuration - passed;
        if (left > left.zero()) {
            const Common::WaitScope waited("frame limiter");
            std::this_thread::sleep_for(left);
            mLastMeasurement = now + left;
            mLastFrameDuration = mMaxFrameDuration;
        } else {
            mLastMeasurement = now;
            mLastFrameDuration = passed;
        }
    }

private:
    std::chrono::steady_clock::duration mMaxFrameDuration;
    std::chrono::steady_clock::time_point mLastMeasurement;
    std::chrono::steady_clock::duration mLastFrameDuration;
};

inline MWGui::FrameRateLimiter makeFrameRateLimiter(float frameRateLimit) {
    if (frameRateLimit > 0.0f) {
        return MWGui::FrameRateLimiter(std::chrono::duration<float>(1.0f / frameRateLimit));
    }
    return MWGui::FrameRateLimiter(std::chrono::steady_clock::duration::zero());
}
} // namespace MWGui
