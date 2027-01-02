#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace MWPhysics {

class BudgetMeasurement {
    std::array<float, 4> mBudgetHistory{};
    std::array<std::uint32_t, 4> mBudgetStepCount{};
    std::uint32_t mGuesses = 4;

public:
    explicit BudgetMeasurement(const float defaultExpense) {
        mBudgetHistory = { defaultExpense, defaultExpense, defaultExpense, defaultExpense };
        mBudgetStepCount = { 1, 1, 1, 1 };
    }

    void reset(const float defaultExpense) {
        mBudgetHistory = { defaultExpense, defaultExpense, defaultExpense, defaultExpense };
        mBudgetStepCount = { 1, 1, 1, 1 };
        mGuesses = 4;
    }

    void update(double delta, std::uint32_t stepCount, std::size_t cursor) {
        mBudgetHistory[cursor % 4] = static_cast<float>(delta);
        mBudgetStepCount[cursor % 4] = stepCount;
        mGuesses -= mGuesses > 0 ? 1 : 0;
    }

    /// Whether every entry was measured since the reset, which leaves a guess in each.
    bool isMeasured() const { return mGuesses == 0; }

    float get() const {
        float sum = (mBudgetHistory[0] + mBudgetHistory[1] + mBudgetHistory[2] + mBudgetHistory[3]);
        std::uint32_t stepCountSum
            = (mBudgetStepCount[0] + mBudgetStepCount[1] + mBudgetStepCount[2] + mBudgetStepCount[3]);
        return sum / static_cast<float>(stepCountSum);
    }
};

} // namespace MWPhysics
