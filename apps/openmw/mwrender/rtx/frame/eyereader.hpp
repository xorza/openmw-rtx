#pragma once

#include <optional>
#include <string_view>

#include <osg/Matrixd>

#include <components/rtx/frame/camera.hpp>
#include <components/rtx/options/frameextents.hpp>

namespace MWRender
{
    struct EyeState;

    /// The game's camera as the trace takes it, and the one line said of a camera it refuses.
    class EyeReader
    {
    public:
        /// The two eyes a frame of `extents` is traced through, off the camera's `view` matrix as the update traversal
        /// settled it and what the game says of the `eye`. Nothing for a camera with no basis to look along or a field
        /// of view outside 0 to 180 degrees, said the first time alone: a camera nobody filled in and a real defect
        /// look identical from here until it is said how often it happens.
        std::optional<Rtx::Viewpoint> read(
            const EyeState& eye, const osg::Matrixd& view, const Rtx::FrameExtents& extents);

    private:
        void refuse(std::string_view why);

        bool mRefused = false;
    };
}
