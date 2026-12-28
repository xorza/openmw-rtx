#pragma once

#include <cstdint>

namespace Rtx
{
    class PipelineLayout;

    /// Which of the trace's layouts a push is made against, and so which bind point it stands at.
    enum class TraceBind : std::uint8_t
    {
        /// The stages', compute.
        Stages,

        /// The launches', ray tracing.
        Launches,
    };

    /// The layouts every kernel of the trace is made against, one a push block.
    struct TraceLayouts
    {
        /// Compute: the stages', pushed `Shaders::StageConstants`.
        const PipelineLayout& mStages;

        /// Ray tracing: the launches', pushed nothing.
        const PipelineLayout& mLaunches;

        /// Ray tracing: the sprites' composite's, which binds the shown frame beside the rest and is pushed
        /// `Shaders::PuffConstants`.
        const PipelineLayout& mComposite;
    };
}
