#include "framedescriber.hpp"

#include <cassert>
#include <utility>

#include <osg/Vec3d>
#include <osg/Vec3f>

#include <components/rtx/frame/camera.hpp>
#include <components/rtx/frame/framesampling.hpp>

namespace Rtx
{
    FrameDescribed FrameDescriber::describe(const FrameRequest& request, const SceneOrigin& origin)
    {
        assert(request.mSky != nullptr && "a frame described with no sky to read its sheets from");

        FrameDescribed described{ .mTraced{ .mConstants = constantsFor(request.mView, origin), .mCarried = {} },
            .mOptions{} };
        Shaders::VisibilityConstants& constants = described.mTraced.mConstants;
        constants.mRayMask = request.mRayMask;
        constants.mNoLamps = request.mLamps ? 0u : 1u;
        constants.mFrame = request.mSampleFrame;

        described.mOptions = describeWorld(request.mWorld, *request.mSky, mDrift, origin, constants);
        described.mTraced.mCarried = mDrift.get();
        return described;
    }

    Shaders::VisibilityConstants FrameDescriber::describePicture(
        const Viewpoint& view, const SceneOrigin& origin, const GuiTraceOptions& options)
    {
        Shaders::VisibilityConstants camera = constantsFor(view, origin);
        camera.mSun = Shaders::sunSource(options.mLight.mDirection, options.mLight.mIrradiance);
        camera.mAmbient = options.mLight.mAmbient;
        camera.mNoSkyShadows = 1;
        camera.mTransparentBackground = options.mClear[3] < 1.0f ? 1u : 0u;
        camera.mRayMask = options.mRayMask;
        camera.mNoLamps = options.mLamps ? 0u : 1u;
        return camera;
    }

    FramePast FrameDescriber::takePast(const HistoryLoss loss)
    {
        FramePast past = std::exchange(mPast, FramePast{});
        past |= FramePast::of(loss);
        if (past.mEyeLost)
            mPast = FramePast::afterEyeLost();
        mShowsTaken = !past.mEyeLost || !mShowsTaken;
        assert((past.mReprojectionLost || mPrevious.has_value()) && "a past with no camera to reproject");
        return past;
    }

    std::optional<FrameBefore> FrameDescriber::reprojectingFrom(
        const FramePast& past, const Shaders::VisibilityConstants& stated, const SceneOrigin& origin) const
    {
        if (past.mReprojectionLost)
            return std::nullopt;

        // **The two floats first and the corners' whole tiles after, never either eye in the world**: a double
        // holds both differences where the sum of a float and a far corner would round, so two frames about one
        // corner move by what their two floats differ by, and the narrowing is the one rounding.
        const osg::Vec3d between = origin.getWorld() - mPrevious->mAbout.getWorld();
        const osg::Vec3d moved = osg::Vec3d(stated.mOrigin) - osg::Vec3d(mPrevious->mBlock.mOrigin) + between;
        return FrameBefore{ .mBlock = mPrevious->mBlock, .mEyeMotion = osg::Vec3f(moved) };
    }

    void FrameDescriber::traced(const Shaders::VisibilityConstants& stated, const Shaders::VisibilityConstants& sampled,
        const SceneOrigin& origin)
    {
        mPrevious = Traced{ .mBlock = previousOf(stated, sampled), .mAbout = origin };
    }

    std::optional<std::uint32_t> FrameDescriber::getTracedFrame() const
    {
        return mPrevious.has_value() ? std::optional(mPrevious->mBlock.mFrame) : std::nullopt;
    }
}
