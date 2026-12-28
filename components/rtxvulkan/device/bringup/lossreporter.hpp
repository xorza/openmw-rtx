#pragma once

#include <string>

namespace Rtx
{
    /// **What a lost or a stalled device was doing**, asked by the failed call that found it. Whoever owns the clock,
    /// the memory and the queue's markers answers, which the logical device knows nothing of.
    class LossReporter
    {
    public:
        /// What the report of a lost device says after the call that met it: the driver's account of the fault, and
        /// what was in flight.
        virtual std::string describeLoss() const = 0;

        /// What the report of a wait that ran out says after the wait: where the queue's markers stand, and what was
        /// in flight.
        virtual std::string describeStall() const = 0;

    protected:
        LossReporter() = default;
        LossReporter(const LossReporter&) = default;
        LossReporter& operator=(const LossReporter&) = default;
        ~LossReporter() = default;
    };
}
