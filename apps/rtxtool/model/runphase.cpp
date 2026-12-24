#include "runphase.hpp"

#include <cassert>

namespace RtxTool
{
    std::optional<std::size_t> RunSequence::standing() const
    {
        if (const auto* running = std::get_if<Running>(&mPhase))
            return running->mStop;
        if (const auto* probing = std::get_if<Probing>(&mPhase))
            return probing->mStop;
        return std::nullopt;
    }

    std::optional<std::uint32_t> RunSequence::probeSample() const
    {
        const auto* probing = std::get_if<Probing>(&mPhase);
        return probing != nullptr ? std::optional(probing->mSample) : std::nullopt;
    }

    std::size_t RunSequence::getAt() const
    {
        if (const std::optional<std::size_t> stop = standing(); stop.has_value())
            return *stop;
        if (const auto* awaiting = std::get_if<AwaitingStop>(&mPhase))
            return awaiting->mNext;
        return getCount();
    }

    bool RunSequence::followsMeasured() const
    {
        const auto* awaiting = std::get_if<AwaitingStop>(&mPhase);
        return awaiting != nullptr && awaiting->mAfterMeasured;
    }

    void RunSequence::adopted(const std::size_t stops)
    {
        assert(!mCount.has_value() && "a run's stops adopted twice");
        assert(mPhase == RunPhase(AwaitingStop{}) && "a run's stops adopted after its first began");
        mCount = stops;
        if (stops == 0)
            mPhase = Done{};
    }

    void RunSequence::passedOver()
    {
        const auto* awaiting = std::get_if<AwaitingStop>(&mPhase);
        assert(awaiting != nullptr && "a stop passed over that began, or after the run's last");
        assert(mCount.has_value() && "a stop passed over before the run's stops were adopted");
        advancePast(awaiting->mNext, false);
    }

    void RunSequence::began()
    {
        const auto* awaiting = std::get_if<AwaitingStop>(&mPhase);
        assert(awaiting != nullptr && "a stop began while another stood, or after the run's last");
        assert(mCount.has_value() && "a stop began before the run's stops were adopted");
        mPhase = Running{ .mStop = awaiting->mNext };
    }

    void RunSequence::measured(const std::optional<std::uint32_t> probe)
    {
        const auto* running = std::get_if<Running>(&mPhase);
        assert(running != nullptr && "a stop measured that was not running");
        if (probe.has_value())
            mPhase = Probing{ .mStop = running->mStop, .mSample = *probe };
        else
            advancePast(running->mStop, true);
    }

    void RunSequence::failed()
    {
        const auto* running = std::get_if<Running>(&mPhase);
        assert(running != nullptr && "a stop failed that was not running");
        advancePast(running->mStop, false);
    }

    void RunSequence::probed()
    {
        const auto* probing = std::get_if<Probing>(&mPhase);
        assert(probing != nullptr && "a probe came back that none was due of");
        advancePast(probing->mStop, true);
    }

    void RunSequence::advancePast(const std::size_t stop, const bool measured)
    {
        if (stop + 1 < getCount())
            mPhase = AwaitingStop{ .mNext = stop + 1, .mAfterMeasured = measured };
        else
            mPhase = Done{};
    }
}
