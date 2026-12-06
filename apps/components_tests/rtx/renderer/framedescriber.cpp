#include <cstdint>
#include <optional>
#include <tuple>

#include <gtest/gtest.h>

#include <osg/Matrixd>
#include <osg/Vec3f>

#include <apps/components_tests/rtx/support/allocations.hpp>
#include <components/rtx/frame/camera.hpp>
#include <components/rtx/frame/framepast.hpp>
#include <components/rtx/frame/framesampling.hpp>
#include <components/rtx/renderer/framedescriber.hpp>
#include <components/rtx/renderer/renderer.hpp>
#include <components/rtx/scene/sceneorigin.hpp>
#include <components/rtx/shaders/visibility.h>
#include <components/rtx/world/frameworld.hpp>
#include <components/rtx/world/skycontent.hpp>

namespace Rtx
{
    namespace
    {
        Viewpoint viewpoint()
        {
            const osg::Matrixd view = osg::Matrixd::lookAt(
                osg::Vec3f(0.0f, -10.0f, 2.0f), osg::Vec3f(0.0f, 0.0f, 0.0f), osg::Vec3f(0.0f, 0.0f, 1.0f));
            const std::optional<Viewpoint> made = makeCameraFromView(view, 60.0f, 32, 16, 1.0f, 1000.0f);
            EXPECT_TRUE(made.has_value());
            return *made;
        }

        /// **What the histories lost is folded and spent, and the first frame has no past.** The first
        /// past is everything; one taken after it holds only what the host's loss adds, a cut the
        /// reprojection and the eye and not the water, and nothing at all with no loss; a resize
        /// noted between two takes loses the reprojection alone, beside a loss of a worldspace, which
        /// loses the water too. Only a past that keeps the reprojection names a camera, the one the
        /// last trace kept.
        TEST(RtxFrameDescriberTest, aFramesPastIsWhatWasLostSinceTheLastTraceAndIsSpent)
        {
            FrameDescriber describer;
            EXPECT_FALSE(describer.getTracedFrame().has_value());

            const FramePast first = describer.takePast(HistoryLoss::None);
            EXPECT_TRUE(first.mReprojectionLost && first.mEyeLost && first.mWaterLost) << "the first frame had a past";
            Shaders::VisibilityConstants stated = constantsFor(viewpoint(), SceneOrigin());
            stated.mFrame = 7;
            EXPECT_FALSE(describer.reprojectingFrom(first, stated, SceneOrigin()).has_value());
            describer.traced(stated, stated, SceneOrigin());
            EXPECT_EQ(describer.getTracedFrame(), std::optional<std::uint32_t>(7u));

            EXPECT_FALSE(describer.showsTaken()) << "a frame that lost the eye is metered and not shown";
            const FramePast kept = describer.takePast(HistoryLoss::None);
            EXPECT_EQ(kept, FramePast::afterEyeLost()) << "the frame after an eye lost meters again, and loses no more";
            EXPECT_TRUE(describer.showsTaken());
            EXPECT_EQ(describer.takePast(HistoryLoss::None), FramePast{}) << "the loss was not spent";
            const std::optional<FrameBefore> before = describer.reprojectingFrom(kept, stated, SceneOrigin());
            ASSERT_TRUE(before.has_value());
            EXPECT_EQ(before->mBlock.mFrame, 7u);
            EXPECT_EQ(before->mEyeMotion, osg::Vec3f()) << "an eye that stood";

            const FramePast cut = describer.takePast(HistoryLoss::Cut);
            EXPECT_TRUE(cut.mReprojectionLost && cut.mEyeLost);
            EXPECT_FALSE(cut.mWaterLost) << "a cut lost the wake";
            EXPECT_FALSE(describer.showsTaken());

            // **One frame unshown at the most on end**: a cut on the frame after a cut is a cut whole and is
            // shown, the third on end is not, and the frame after the last meters again.
            EXPECT_TRUE(describer.takePast(HistoryLoss::Cut).mEyeLost);
            EXPECT_TRUE(describer.showsTaken());
            EXPECT_TRUE(describer.takePast(HistoryLoss::Cut).mEyeLost);
            EXPECT_FALSE(describer.showsTaken());
            EXPECT_EQ(describer.takePast(HistoryLoss::None), FramePast::afterEyeLost());
            EXPECT_TRUE(describer.showsTaken());

            describer.lose(FramePast::resized());
            const FramePast resized = describer.takePast(HistoryLoss::None);
            EXPECT_TRUE(resized.mReprojectionLost);
            EXPECT_FALSE(resized.mEyeLost || resized.mExposureLost || resized.mWaterLost)
                << "a resize lost the eye or the wake";
            EXPECT_TRUE(describer.showsTaken());

            describer.lose(FramePast::resized());
            const FramePast moved = describer.takePast(HistoryLoss::Worldspace);
            EXPECT_TRUE(moved.mReprojectionLost && moved.mEyeLost && moved.mWaterLost);
        }

        /// **The eye's motion is taken between the eyes two blocks hold, each carried to the world by the origin
        /// its block is about**, so a frame that takes another origin reprojects as any other does. An eye
        /// 4,095.875 west of the corner at -118 and 12 tiles, (-966,656, 98,304), is nearest it; 0.875 further on
        /// it is past the half tile and nearest the corner a tile west, -974,848, which it stands 4,095.25
        /// east of. The blocks' own eyes differ by 8,191.125 and the eye moved 0.875, three up.
        TEST(RtxFrameDescriberTest, theEyesMotionIsTakenInTheWorldAcrossAChangeOfOrigin)
        {
            const Misc::WorldPosition before(-970751.875, 98304.0, 100.0);
            const Misc::WorldPosition after(-970752.75, 98304.0, 103.0);
            const SceneOrigin held = SceneOrigin::nearest(before);
            const SceneOrigin taken = SceneOrigin::nearest(after);
            ASSERT_EQ(held.getWorld(), Misc::WorldPosition(-966656.0, 98304.0, 0.0));
            ASSERT_EQ(taken.getWorld(), Misc::WorldPosition(-974848.0, 98304.0, 0.0));

            FrameDescriber describer;
            const SkyContent sky;
            FrameRequest request;
            request.mSky = &sky;
            request.mView = viewpoint();
            WorldOptions described;

            request.mView.mEye = before;
            const FrameTraced first = describer.describe(request, held, described);
            EXPECT_EQ(first.mConstants.mOrigin, osg::Vec3f(-4095.875f, 0.0f, 100.0f));
            std::ignore = describer.takePast(HistoryLoss::None);
            describer.traced(first.mConstants, first.mConstants, held);

            request.mView.mEye = after;
            const FrameTraced second = describer.describe(request, taken, described);
            EXPECT_EQ(second.mConstants.mOrigin, osg::Vec3f(4095.25f, 0.0f, 103.0f));

            const std::optional<FrameBefore> past
                = describer.reprojectingFrom(describer.takePast(HistoryLoss::None), second.mConstants, taken);
            ASSERT_TRUE(past.has_value());
            EXPECT_EQ(past->mEyeMotion, osg::Vec3f(-0.875f, 0.0f, 3.0f));
            EXPECT_EQ(past->mBlock.mOrigin, first.mConstants.mOrigin) << "the block the frame before was laid about";

            // The same blocks said to be about one origin are an eye that came 8,191.125 east.
            EXPECT_EQ(describer.reprojectingFrom(FramePast{}, second.mConstants, held)->mEyeMotion,
                osg::Vec3f(8191.125f, 0.0f, 3.0f));
        }

        /// **A frame is described without an allocation** once the describer has described one: the viewpoint's
        /// half, the sampling and the world laid over it (`describeWorld`, which holds the same of itself).
        TEST(RtxFrameDescriberTest, aFrameIsDescribedWithoutAnAllocation)
        {
            FrameDescriber describer;
            const SkyContent sky;
            FrameRequest request;
            request.mView = viewpoint();
            request.mSampleFrame = 3;
            request.mSky = &sky;
            WorldOptions described;
            std::ignore = describer.describe(request, SceneOrigin(), described);

            FrameTraced traced;
            EXPECT_EQ(
                Testing::allocationsIn([&] { traced = describer.describe(request, SceneOrigin(), described); }), 0u);
            EXPECT_EQ(traced.mConstants.mFrame, 3u);
        }

        /// **A picture is described off its viewpoint and its options alone**: its own sun and
        /// ambient, no shadows from the sky, the classes and the lamps it names, and a backdrop
        /// that stops where nothing was hit exactly where the clear is less than opaque.
        TEST(RtxFrameDescriberTest, aPictureIsItsViewpointUnderItsOwnLight)
        {
            GuiTraceOptions options;
            options.mClear = { 0.0f, 0.0f, 0.0f, 0.5f };
            options.mRayMask = Shaders::MASK_STATIC;
            options.mLamps = false;
            options.mLight = PictureLight{ .mDirection = osg::Vec3f(0.0f, 0.0f, 1.0f),
                .mIrradiance = osg::Vec3f(3.0f, 2.0f, 1.0f),
                .mAmbient = osg::Vec3f(0.25f, 0.5f, 0.75f) };

            const Shaders::VisibilityConstants pictured
                = FrameDescriber::describePicture(viewpoint(), SceneOrigin(), options);
            const Shaders::SkySource sun
                = Shaders::sunSource(osg::Vec3f(0.0f, 0.0f, 1.0f), osg::Vec3f(3.0f, 2.0f, 1.0f));
            EXPECT_EQ(pictured.mSun.mDirection, sun.mDirection);
            EXPECT_EQ(pictured.mSun.mIrradiance, sun.mIrradiance);
            EXPECT_EQ(pictured.mAmbient, osg::Vec3f(0.25f, 0.5f, 0.75f));
            EXPECT_EQ(pictured.mNoSkyShadows, 1u);
            EXPECT_EQ(pictured.mTransparentBackground, 1u);
            EXPECT_EQ(pictured.mRayMask, Shaders::MASK_STATIC);
            EXPECT_EQ(pictured.mNoLamps, 1u);
            EXPECT_EQ(pictured.mEyes.mWorld.mWidth, 32u);

            options.mClear[3] = 1.0f;
            options.mLamps = true;
            const Shaders::VisibilityConstants opaque
                = FrameDescriber::describePicture(viewpoint(), SceneOrigin(), options);
            EXPECT_EQ(opaque.mTransparentBackground, 0u) << "an opaque clear stopped where nothing was hit";
            EXPECT_EQ(opaque.mNoLamps, 0u);
        }
    }
}
