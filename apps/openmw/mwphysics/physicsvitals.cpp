#include "physicsvitals.hpp"

#include <format>

#include <components/vitals/board.hpp>
#include <components/vitals/figure.hpp>

#include "mtphysics.hpp"

namespace MWPhysics {
PhysicsVitals::PhysicsVitals(Vitals::Board& board)
    : mBoard(board)
    , mStepsFigure(board.addFigure("physics steps", Vitals::Unit::Number, Vitals::Kind::Total)) {}

void PhysicsVitals::tell(const PhysicsSteps& steps) {
    mSteps += steps.mTaken;
    mStepsFigure.set(static_cast<double>(mSteps));
    if (steps.mIsMeasured && steps.mTaken < steps.mDue) {
        // Short enough to need no allocation.
        mBoard.raise(
            sPhysicsBehind,
            { .mSubject = "steps",
                .mNote = std::format("{} of {}", steps.mTaken, steps.mDue),
                .mWorst = static_cast<double>(steps.mDue - steps.mTaken) }
        );
    }
}
} // namespace MWPhysics
