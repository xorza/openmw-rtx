#pragma once

#include <array>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <span>

#include <components/rtx/renderer/framezone.hpp>
#include <components/rtx/shaders/gbuffer.h>

#include "stage.hpp"
#include "tracetuple.hpp"

namespace Rtx
{
    /// One recording of a stage: its row, and the bounce ray it is recorded for, nought where its row is no ray's.
    struct StageStep
    {
        Stage mStage = Stage::Visibility;
        std::uint32_t mRay = 0;
    };

    /// The stages one frame records, in the order it records them.
    class StageSteps
    {
    public:
        /// Room for every row once and a bounce ray's rows a ray: one more than any frame records, since the
        /// ambient's stage stands in for the rays' and never beside them.
        static constexpr std::size_t sMax = [] {
            std::size_t most = 0;
            for (const StageRow& row : sStages)
                most += row.mWhen == StageWhen::EachBounceRay ? Shaders::MAX_BOUNCE_RAYS : 1;
            return most;
        }();

        constexpr void add(const StageStep step)
        {
            assert(mCount < sMax && "more stages than a frame records");
            mSteps[mCount++] = step;
        }

        constexpr std::span<const StageStep> get() const { return { mSteps.data(), mCount }; }

    private:
        std::array<StageStep, sMax> mSteps{};
        std::size_t mCount = 0;
    };

    /// What a frame of `frame` records: `sStages`' rows in order, those its frame records, and the rows a bounce
    /// ray runs together once a ray, each ray's over the list it appended.
    constexpr StageSteps stepsOf(const StageFrame& frame)
    {
        StageSteps steps;
        for (std::size_t row = 0; row < sStages.size();)
        {
            if (sStages[row].mWhen != StageWhen::EachBounceRay)
            {
                if (recordsIn(sStages[row].mWhen, frame))
                    steps.add(StageStep{ .mStage = static_cast<Stage>(row), .mRay = 0 });
                ++row;
                continue;
            }

            std::size_t end = row;
            while (end < sStages.size() && sStages[end].mWhen == StageWhen::EachBounceRay)
                ++end;
            for (std::uint32_t ray = 0; ray < frame.mBounceRays; ++ray)
                for (std::size_t each = row; each < end; ++each)
                    steps.add(StageStep{ .mStage = static_cast<Stage>(each), .mRay = ray });
            row = end;
        }
        return steps;
    }

    /// Where the run of `steps` that begins at `at` ends: the steps after it timed in its zone, which one opening
    /// of the zone holds (`docs/architecture.md`, "Stages that share a zone open it once").
    constexpr std::size_t zoneRunEnd(const std::span<const StageStep> steps, const std::size_t at)
    {
        assert(at < steps.size());

        std::size_t end = at + 1;
        while (end < steps.size() && rowOf(steps[end].mStage).mZone == rowOf(steps[at].mStage).mZone)
            ++end;
        return end;
    }

    /// Whether a frame of `frame` opens every zone of its stages as often as the zone states and no more
    /// (`frameOpensMax`).
    constexpr bool opensZonesAsStated(const StageFrame& frame)
    {
        std::array<std::uint32_t, sFrameZoneCount> opens{};
        const StageSteps recorded = stepsOf(frame);
        const std::span<const StageStep> steps = recorded.get();
        for (std::size_t at = 0; at < steps.size(); at = zoneRunEnd(steps, at))
        {
            const FrameZone zone = rowOf(steps[at].mStage).mZone;
            if (++opens[static_cast<std::size_t>(zone)] > frameOpensMax(zone))
                return false;
        }
        return true;
    }

    // A row timed in a zone apart from the zone's other rows opens it again, a second query under one name.
    static_assert(
        [] {
            for (std::uint32_t tuple = 0; tuple < TraceTuple::sCount; ++tuple)
                for (const bool sunUp : { false, true })
                    for (std::uint32_t rays = 0; rays <= Shaders::MAX_BOUNCE_RAYS; ++rays)
                        if (!opensZonesAsStated(
                                StageFrame{ .mTuple = TraceTuple::at(tuple), .mSunUp = sunUp, .mBounceRays = rays }))
                            return false;
            return true;
        }(),
        "a frame's stages open a zone more often than the zone states");
}
