#include "stages.hpp"

#include <cassert>
#include <cstddef>
#include <cstdint>

#include <volk.h>

#include <components/rtx/shaders/gbuffer.h>
#include <components/rtx/shaders/scene.h>
#include <components/rtx/shaders/sky.h>
#include <components/rtxvulkan/device/gputimer.hpp>
#include <components/rtxvulkan/frame/gbuffer.hpp>
#include <components/rtxvulkan/pipeline/dispatch.hpp>
#include <components/rtxvulkan/pipeline/pipeline.hpp>
#include <components/rtxvulkan/shaders/shared/fields.h>
#include <components/rtxvulkan/shaders/shared/traceconstants.h>

#include "stage.hpp"
#include "tracekernels.hpp"

namespace Rtx
{
    namespace
    {
        /// One row's dispatches for the bounce ray `ray`: a kernel a class over its class's list, or the row's one.
        void recordRow(const VkCommandBuffer commands, const StagesRun& run, const Stage stage, const std::uint32_t ray)
        {
            const StageRow& row = rowOf(stage);
            const Shaders::Camera& camera = run.mConstants.mEyes.mWorld;
            const GpuZone timed(run.mTimer, commands, row.mZone);

            if (row.mRuns == StageRuns::ClassLists)
            {
                // **A kernel a class over its class's list**, each behind the one before, which wrote the same
                // images though not the same pixels, and only the classes the frame's tuple lists any tile under
                // (`stageClassOf`).
                const auto kinds = static_cast<std::uint32_t>(run.mTuple.mClass) + 1;
                for (std::uint32_t kind = 0; kind < kinds; ++kind)
                {
                    if (kind > 0)
                        GBuffer::handToStage(commands);
                    const ComputePipeline<Shaders::StageConstants>& kernel
                        = run.mKernels.stage(stage, run.mTuple, static_cast<StageClass>(kind));
                    const std::uint32_t list = row.mList + kind;
                    bind(commands, kernel);
                    kernel.push(commands, Shaders::StageConstants{ .mRay = ray, .mList = list });
                    run.mChannels.dispatchOver(commands, list);
                }
                return;
            }

            const ComputePipeline<Shaders::StageConstants>& kernel = run.mKernels.stage(stage, run.mTuple);
            bind(commands, kernel);
            kernel.push(commands, Shaders::StageConstants{ .mRay = ray, .mList = row.mList });
            switch (row.mRuns)
            {
                case StageRuns::Everywhere:
                    // Each field's half in whole groups of its own (`fieldGroupsAcross`).
                    vkCmdDispatch(commands,
                        2 * Shaders::fieldGroupsAcross(camera.mWidth, Shaders::TRACE_WORKGROUP_WIDTH),
                        groupsFor(camera.mHeight, Shaders::TRACE_WORKGROUP_HEIGHT), 1);
                    return;
                case StageRuns::List:
                    run.mChannels.dispatchOver(commands, row.mList);
                    return;
                case StageRuns::RayLandings:
                    run.mChannels.dispatchOver(commands, row.mList + ray);
                    return;
                case StageRuns::LampTiles:
                    vkCmdDispatch(commands, groupsFor(camera.mWidth, Shaders::LAMP_LIST_TILE),
                        groupsFor(camera.mHeight, Shaders::LAMP_LIST_TILE), 1);
                    return;
                case StageRuns::ClassLists:
                    break;
            }
            assert(false && "a row run in no way");
        }
    }

    void recordStages(const VkCommandBuffer commands, const StagesRun& run)
    {
        const Shaders::VisibilityConstants& constants = run.mConstants;
        assert(run.mChannels.getWidth() >= constants.mEyes.mWorld.mWidth);
        assert(run.mChannels.getHeight() >= constants.mEyes.mWorld.mHeight);
        assert(constants.mBounceRays <= Shaders::MAX_BOUNCE_RAYS
            && "a count of bounce rays `sampleFrame` should have held from nought to `MAX_BOUNCE_RAYS`");
        assert((constants.mBounceRays <= 1 || run.mChannels.holdsLandingsApart())
            && "a frame of several bounce rays into targets made for one: the profile's count "
               "(`Renderer::setBounceRays`) is the most a frame of the renderer asks");

        const StageFrame frame{
            .mTuple = run.mTuple, .mSunUp = Shaders::lights(constants.mSun), .mBounceRays = constants.mBounceRays
        };

        bool first = true;
        const auto record = [&](const std::size_t row, const std::uint32_t ray) {
            if (!first)
                GBuffer::handToStage(commands);
            first = false;
            recordRow(commands, run, static_cast<Stage>(row), ray);
        };

        for (std::size_t row = 0; row < sStages.size();)
        {
            if (sStages[row].mWhen != StageWhen::EachBounceRay)
            {
                if (recordsIn(sStages[row].mWhen, frame))
                    record(row, 0);
                ++row;
                continue;
            }

            // The rows a bounce ray runs together, once a ray, each ray's over the list it appended.
            std::size_t end = row;
            while (end < sStages.size() && sStages[end].mWhen == StageWhen::EachBounceRay)
                ++end;
            for (std::uint32_t ray = 0; ray < constants.mBounceRays; ++ray)
                for (std::size_t each = row; each < end; ++each)
                    record(each, ray);
            row = end;
        }

        // The host's read of the count is ordered by whoever reads it: `renderFrame` records
        // `Buffer::orderForHostRead` after every pass that could add to it, and a picture's count
        // is read by nobody.
    }
}
