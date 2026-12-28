#include "eyereader.hpp"

#include <optional>
#include <string_view>
#include <utility>

#include <osg/Matrixd>

#include <apps/openmw/mwrender/sceneframe.hpp>
#include <components/debug/debuglog.hpp>
#include <components/rtx/frame/camera.hpp>
#include <components/rtx/options/frameextents.hpp>

namespace MWRender
{
    std::optional<Rtx::Viewpoint> EyeReader::read(
        const EyeState& eye, const osg::Matrixd& view, const Rtx::FrameExtents& extents)
    {
        // The matrix and not a look-at: `getViewMatrixAsLookAt` hands back a point one unit ahead of the eye,
        // where a float ulp is a hundredth of a unit far out in Morrowind's cells, so differencing two such
        // points names a direction a fifth of a degree wide. A direction also carries no roll and borrows the
        // world's up, which has no answer for an eye looking straight up or down. A view matrix carries its own
        // basis. The frame's field of view and not the setting's: the game holds any override (zoom,
        // cutscene, script).
        std::optional<Rtx::Viewpoint> camera = Rtx::makeCameraFromView(
            view, eye.mFieldOfView, extents.mRenderWidth, extents.mRenderHeight, Rtx::sNearPlane, Rtx::sFarPlane);

        // Asked of the builder rather than tested for here, which would copy the builder's contract.
        if (!camera.has_value())
        {
            refuse(Rtx::isFieldOfView(eye.mFieldOfView) ? "the view matrix has no basis to look along"
                                                        : "its field of view is outside 0 to 180 degrees");
            return std::nullopt;
        }

        // A script's projection offset: the same fraction of the picture at the traced extent as at
        // the frame's. The arms' eye is built after it and keeps it, as the rasterizer shifts the
        // arms' projection too.
        Rtx::shiftPicture(camera->mEyes.mWorld, eye.mProjectionShift);

        // The arms' own eye, at the field of view the game draws them through.
        const std::optional<Rtx::Shaders::Camera> arms
            = Rtx::cameraAtFieldOfView(camera->mEyes.mWorld, eye.mArmsFieldOfView);
        if (!arms.has_value())
        {
            refuse("the arms' field of view is outside 0 to 180 degrees");
            return std::nullopt;
        }
        camera->mEyes.mArms = *arms;
        return camera;
    }

    void EyeReader::refuse(const std::string_view why)
    {
        if (!std::exchange(mRefused, true))
            Log(Debug::Warning) << "Ray tracing skipped a frame: " << why;
    }
}
