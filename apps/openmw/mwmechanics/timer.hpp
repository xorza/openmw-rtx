#pragma once

#include <components/common/random/rng.hpp>

namespace MWMechanics {
enum class TimerStatus {
    Waiting,
    Elapsed,
};

class DeviatingPeriodicTimer {
public:
    explicit DeviatingPeriodicTimer(float period, float deviation, float timeLeft)
        : mPeriod(period)
        , mDeviation(deviation)
        , mTimeLeft(timeLeft) {}

    TimerStatus update(float duration, Common::Rng::Generator& prng) {
        if (mTimeLeft > 0) {
            mTimeLeft -= duration;
            return TimerStatus::Waiting;
        }

        mTimeLeft = Common::Rng::deviate(mPeriod, mDeviation, prng);
        return TimerStatus::Elapsed;
    }

    void reset(float timeLeft) { mTimeLeft = timeLeft; }

private:
    const float mPeriod;
    const float mDeviation;
    float mTimeLeft;
};
} // namespace MWMechanics
