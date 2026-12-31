#pragma once

#include <components/common/random/rng.hpp>

#include "timer.hpp"

namespace MWMechanics {
constexpr float AI_REACTION_TIME = 0.25f;

class AiReactionTimer {
public:
    static constexpr float sDeviation = 0.1f;

    explicit AiReactionTimer(Common::Rng::Generator& prng)
        : mPrng{ prng }
        , mImpl{ AI_REACTION_TIME, sDeviation, Common::Rng::deviate(0, sDeviation, prng) } {}

    MWMechanics::TimerStatus update(float duration) { return mImpl.update(duration, mPrng); }

    void reset() { mImpl.reset(Common::Rng::deviate(0, sDeviation, mPrng)); }

private:
    Common::Rng::Generator& mPrng;
    MWMechanics::DeviatingPeriodicTimer mImpl;
};
} // namespace MWMechanics
