#pragma once

#include <cstdint>
#include <optional>

#include <components/rtx/frame/framepast.hpp>
#include <components/rtx/frame/framesampling.hpp>
#include <components/rtx/scene/sceneorigin.hpp>
#include <components/rtx/shaders/visibility.h>
#include <components/rtx/world/frameworld.hpp>

#include "renderer.hpp"

namespace Rtx
{
    /// A frame as `FrameDescriber::describe` describes it: the block it is traced with, and what rides beside the
    /// block for the display chain and the sea.
    struct FrameDescribed
    {
        FrameTraced mTraced;
        WorldOptions mOptions;
    };

    /// What a frame is described with before a backend traces it, and what it carries from one
    /// frame to the next: the air's drift downwind, the histories' losses since the last trace, and
    /// the camera the next frame reprojects against. A picture inside the interface is described
    /// here too, from its viewpoint and its options alone. **API-neutral**, so a backend records
    /// what this composed and composes nothing of its own.
    class FrameDescriber
    {
    public:
        /// The block `request` asks to be traced with, before its sampling: the viewpoint's half
        /// (`constantsFor`) about `origin`, what the eye draws, the sampler's frame, and the world laid over it
        /// (`describeWorld`), which steps the drift by the reading's clock, with what rides beside the block.
        ///
        /// @param origin the origin of the scene the frame is traced against, as it was handed over
        ///        (`SceneDesc::getOrigin`).
        FrameDescribed describe(const FrameRequest& request, const SceneOrigin& origin);

        /// The block a picture inside the interface is traced with, off `view` about its scene's `origin` and the
        /// light, classes and backdrop `options` name: its sun and ambient its own, no sky shadows, and a
        /// backdrop that stops where nothing was hit wherever the clear is less than opaque.
        static Shaders::VisibilityConstants describePicture(
            const Viewpoint& view, const SceneOrigin& origin, const GuiTraceOptions& options);

        /// Stands the air at `air`, so the next frame describes it carried from there.
        void holdAir(const AirClock& air) { mDrift.hold(air.mCarried, air.mSky.mSeconds); }

        /// Notes what the histories lost since the last trace: a resize, a world built again.
        void lose(const FramePast& lost) { mPast |= lost; }

        /// What the next frame's past is worth: every loss noted since the last trace, with what the
        /// frame's own `loss` adds. Spent: the frame after begins with none, or, after a frame that lost the
        /// eye, with `FramePast::afterEyeLost`.
        FramePast takePast(HistoryLoss loss);

        /// Whether the frame whose past was last taken is one to show (`FrameTraced::mShown`): every frame but
        /// one that lost the eye, and that one too where the frame before it went unshown, **one at the most on
        /// end**, so a clock a script moves on every frame freezes no picture.
        bool showsTaken() const { return mShowsTaken; }

        /// The frame to reproject a frame `stated` about `origin` against, or nothing where `past` lost the
        /// reprojection. **Where the one subtraction of two eyes happens**: each block's own, which is where its
        /// rays begin, and the step between the origins the two blocks are about, in doubles.
        std::optional<FrameBefore> reprojectingFrom(
            const FramePast& past, const Shaders::VisibilityConstants& stated, const SceneOrigin& origin) const;

        /// Keeps what the next frame reprojects against, of a frame `stated` about `origin` and traced as
        /// `sampled` (`previousOf`).
        void traced(const Shaders::VisibilityConstants& stated, const Shaders::VisibilityConstants& sampled,
            const SceneOrigin& origin);

        /// The sampler's frame the last trace was taken at, which says how its fields lie, or
        /// nothing before the first.
        std::optional<std::uint32_t> getTracedFrame() const;

    private:
        FogDrift mDrift;

        /// Everything before the first frame: it has no past.
        FramePast mPast = FramePast::everything();
        bool mShowsTaken = true;

        /// What `previousOf` kept of the frame last traced, and the origin that block is about.
        struct Traced
        {
            Shaders::VisibilityConstants mBlock{};
            SceneOrigin mAbout;
        };
        std::optional<Traced> mPrevious;
    };
}
