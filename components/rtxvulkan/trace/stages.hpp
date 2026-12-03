#pragma once

#include <vulkan/vulkan_core.h>

#include <components/rtx/shaders/visibility.h>

#include "tracetuple.hpp"

namespace Rtx
{
    class GBuffer;
    class GpuTimer;
    class TraceKernels;

    /// What the stages of one trace are recorded with.
    struct StagesRun
    {
        const TraceKernels& mKernels;

        /// Whose lists the stages run over, and whose channels they write.
        const GBuffer& mChannels;

        /// The tuple the frame runs, which `TraceKernels::tupleFor` answered: one for every stage, so they agree
        /// whichever tuple lands while they are recorded.
        TraceTuple mTuple;

        /// The frame's block as the trace was asked for it: its extent, its sun and its bounce rays.
        const Shaders::VisibilityConstants& mConstants;

        /// Where the stages' zones go, or nothing where nobody is counting.
        GpuTimer* mTimer = nullptr;
    };

    /// Records the stages of one trace in `sStages`' order, each behind everything the one before wrote, in its
    /// row's zone, which the rows recorded in a run that share one open once, pushed which bounce ray it is and
    /// the list it runs over (`Shaders::StageConstants`). Set 0 stands pushed against the stages' layout
    /// (`TraceInputs::push`).
    void recordStages(VkCommandBuffer commands, const StagesRun& run);
}
