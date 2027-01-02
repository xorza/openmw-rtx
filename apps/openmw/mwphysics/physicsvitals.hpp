#pragma once

#include <cstdint>

#include <components/vitals/figure.hpp>
#include <components/vitals/flag.hpp>

namespace Vitals {
class Board;
}

namespace MWPhysics {
struct PhysicsSteps;

/// A frame had more steps to take than it may, and took fewer and longer ones.
inline constexpr Vitals::Flag sPhysicsBehind{ .mName = "physics-behind", .mWeight = Vitals::Weight::Sign };

/// What the physics tells the vitals of each frame's steps.
class PhysicsVitals {
public:
    explicit PhysicsVitals(Vitals::Board& board);

    void tell(const PhysicsSteps& steps);

private:
    Vitals::Board& mBoard;
    std::uint64_t mSteps = 0;
    Vitals::Figure mStepsFigure;
};
} // namespace MWPhysics
