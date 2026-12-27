#include <cfloat>
#include <cstdint>
#include <utility>

#include <gtest/gtest.h>

#include <osg/Vec2f>
#include <osg/Vec3f>
#include <vulkan/vulkan_core.h>

#include <components/rtx/options/upscale.hpp>
#include <components/rtx/shaders/camera.h>
#include <components/rtx/shaders/hosttypes.h>
#include <components/rtx/shaders/scene.h>
#include <components/rtxvulkan/shaders/shared/fsr.h>
#include <components/rtxvulkan/upscale/fsrframe.hpp>

namespace Rtx
{
    namespace
    {
        /// A pinhole eye whose image plane at unit distance is 0.75 wide and 0.5 tall either way of
        /// its centre: the tangents of its half angles.
        Shaders::Camera eyeWithJitter(const osg::Vec2f& jitter)
        {
            Shaders::Camera camera{};
            camera.mBasis.mForward = osg::Vec3f(0.0f, 1.0f, 0.0f);
            camera.mBasis.mRight = osg::Vec3f(0.75f, 0.0f, 0.0f);
            camera.mBasis.mUp = osg::Vec3f(0.0f, 0.0f, 0.5f);
            camera.mJitter = jitter;
            return camera;
        }

        /// Quality's eighteen phases at 1920 wide, unless a test names others, after a frame that
        /// sampled at `previous`.
        FsrFrame::Frame frameAt(VkExtent2D render, VkExtent2D output, const osg::Vec2f& jitter,
            const osg::Vec2f& previous = osg::Vec2f(), std::uint32_t phases = 18)
        {
            return FsrFrame::Frame{
                .mRender = render,
                .mOutput = output,
                .mCamera = eyeWithJitter(jitter),
                .mPreviousJitter = previous,
                .mJitterPhases = phases,
                .mSeconds = 0.016f,
            };
        }

        /// **The frame in FSR's terms, by hand.** Quality at 1920×1080 traces 1280×720: a motion
        /// vector in render pixels is scaled into UV by one over those, the downscale is 2/3 either
        /// way, the phases and the seconds are what was handed in. The jitter is the trace's
        /// negated, `FsrFrame` says why. The depth factors are the reversed, infinite branch of
        /// `setupDeviceDepthToViewSpaceDepthParams` with a near plane of `sNear`: `-FLT_EPSILON`,
        /// the near plane, and the half extents' tangents.
        TEST(RtxFsrFrameTest, aFrameIsTheTracesOwnNumbersInFsrsTerms)
        {
            FsrFrame state;
            EXPECT_TRUE(state.isFresh()) << "a new context has no history";
            const Shaders::FsrConstants& first
                = state.advance(frameAt({ 1280, 720 }, { 1920, 1080 }, osg::Vec2f(0.25f, -0.125f)));
            EXPECT_FALSE(state.isFresh()) << "the first frame spends the freshness";

            EXPECT_EQ(first.mRenderSize, Shaders::ivec2(1280, 720));
            EXPECT_EQ(first.mUpscaleSize, Shaders::ivec2(1920, 1080));
            EXPECT_EQ(first.mJitter, osg::Vec2f(-0.25f, 0.125f));
            EXPECT_FLOAT_EQ(first.mMotionVectorScale.x(), 1.0f / 1280.0f);
            EXPECT_FLOAT_EQ(first.mMotionVectorScale.y(), 1.0f / 720.0f);
            EXPECT_FLOAT_EQ(first.mDownscaleFactor.x(), 2.0f / 3.0f);
            EXPECT_FLOAT_EQ(first.mDownscaleFactor.y(), 2.0f / 3.0f);
            EXPECT_EQ(first.mJitterPhases, 18.0f);
            EXPECT_EQ(first.mDeltaTime, 0.016f) << "the seconds handed in, divided by nothing";
            EXPECT_EQ(first.mFrameIndex, 0.0f) << "the first frame has no history";
            EXPECT_FLOAT_EQ(first.mTanHalfFov, 0.75f);
            EXPECT_FLOAT_EQ(first.mViewSpaceToMetres, 1.0f / Shaders::UNITS_PER_METRE);
            EXPECT_EQ(first.mDeviceToViewDepth.x(), -FLT_EPSILON);
            EXPECT_EQ(first.mDeviceToViewDepth.y(), sUpscaleNear);
            EXPECT_FLOAT_EQ(first.mDeviceToViewDepth.z(), 0.75f);
            EXPECT_FLOAT_EQ(first.mDeviceToViewDepth.w(), 0.5f);
            EXPECT_FALSE(state.readsSecond()) << "the SDK's first frame reads the first of each pair";

            // The next frame carries this one's extents as the previous ones and the jitter the
            // frame's sampling says came before it, negated, counts one, and turns to the other of
            // each pair.
            const Shaders::FsrConstants& second = state.advance(
                frameAt({ 1280, 720 }, { 1920, 1080 }, osg::Vec2f(-0.5f, 0.5f), osg::Vec2f(0.25f, -0.125f)));
            EXPECT_EQ(second.mPreviousJitter, osg::Vec2f(-0.25f, 0.125f));
            EXPECT_EQ(second.mJitter, osg::Vec2f(0.5f, -0.5f));
            EXPECT_EQ(second.mPreviousRenderSize, Shaders::ivec2(1280, 720));
            EXPECT_EQ(second.mFrameIndex, 1.0f);
            EXPECT_TRUE(state.readsSecond());

            // A reset starts the count again and keeps what it carries, for one frame only.
            state.reset();
            EXPECT_TRUE(state.isFresh());
            const Shaders::FsrConstants& reset = state.advance(
                frameAt({ 1280, 720 }, { 1920, 1080 }, osg::Vec2f(0.0f, 0.0f), osg::Vec2f(-0.5f, 0.5f)));
            EXPECT_EQ(reset.mFrameIndex, 0.0f);
            EXPECT_EQ(reset.mPreviousJitter, osg::Vec2f(0.5f, -0.5f));
            EXPECT_EQ(reset.mPreviousRenderSize, Shaders::ivec2(1280, 720));
            EXPECT_EQ(reset.mPreviousUpscaleSize, Shaders::ivec2(1920, 1080));
            EXPECT_FALSE(state.readsSecond()) << "a reset does not stop the parity";
            EXPECT_EQ(state.advance(frameAt({ 1280, 720 }, { 1920, 1080 }, osg::Vec2f())).mFrameIndex, 1.0f);

            // A restart is a new context: a first frame that carries nothing, on the first half.
            state.restart();
            EXPECT_TRUE(state.isFresh());
            const Shaders::FsrConstants& restarted
                = state.advance(frameAt({ 960, 540 }, { 1920, 1080 }, osg::Vec2f(0.25f, 0.25f)));
            EXPECT_EQ(restarted.mFrameIndex, 0.0f);
            EXPECT_EQ(restarted.mPreviousJitter, osg::Vec2f(0.0f, 0.0f));
            EXPECT_EQ(restarted.mPreviousRenderSize, Shaders::ivec2(0, 0));
            EXPECT_EQ(restarted.mPreviousUpscaleSize, Shaders::ivec2(0, 0));
            EXPECT_FALSE(state.readsSecond());
        }

        /// **A reversed, infinite depth comes back as the view depth it was made from.** The
        /// callbacks write `near / z`; FSR reads `factor[1] / (depth - factor[0])`, which is `z` up to
        /// the epsilon the SDK adds so that the sky's nought is not a division by nought: a relative
        /// error of `z * FLT_EPSILON / near` at most, 2.4e-3 at twenty thousand units.
        TEST(RtxFsrFrameTest, theDepthTheCallbacksWriteIsTheViewDepthFsrReadsBack)
        {
            FsrFrame state;
            const Shaders::FsrConstants& constants
                = state.advance(frameAt({ 1920, 1080 }, { 1920, 1080 }, osg::Vec2f()));

            for (const float z : { 1.0f, 30.0f, 700.0f, 20000.0f })
            {
                const float device = sUpscaleNear / z;
                const float view = constants.mDeviceToViewDepth.y() / (device - constants.mDeviceToViewDepth.x());
                EXPECT_NEAR(view, z, z * (z * FLT_EPSILON / sUpscaleNear + 1e-6f)) << z;
            }
        }

        /// **A change of phase count walks a step a frame, and a reset takes it at once** — the SDK's
        /// rule. Quality's eighteen to performance's thirty-two at 1920 wide, as the reconstruction
        /// hands them in; the extents move with them and are not what is read.
        TEST(RtxFsrFrameTest, aNewPhaseCountIsWalkedToUnlessTheHistoryIsReset)
        {
            FsrFrame state;
            EXPECT_EQ(
                state.advance(frameAt({ 1280, 720 }, { 1920, 1080 }, osg::Vec2f(), osg::Vec2f(), 18)).mJitterPhases,
                18.0f);
            EXPECT_EQ(
                state.advance(frameAt({ 960, 540 }, { 1920, 1080 }, osg::Vec2f(), osg::Vec2f(), 32)).mJitterPhases,
                19.0f);
            EXPECT_EQ(
                state.advance(frameAt({ 960, 540 }, { 1920, 1080 }, osg::Vec2f(), osg::Vec2f(), 32)).mJitterPhases,
                20.0f);
            EXPECT_EQ(state.advance(frameAt({ 960, 540 }, { 1920, 1080 }, osg::Vec2f(), osg::Vec2f(), 8)).mJitterPhases,
                19.0f)
                << "and a step down where the count asked for fell below";
            state.reset();
            EXPECT_EQ(
                state.advance(frameAt({ 960, 540 }, { 1920, 1080 }, osg::Vec2f(), osg::Vec2f(), 32)).mJitterPhases,
                32.0f);
        }

        /// **The pyramids' dispatch is `ffxSpdSetup` over the whole frame, by hand.** A workgroup a
        /// 64-pixel tile: 1920 / 64 = 30 across and 1080 / 64 = 16.9, so 17 down, 510 in all; as many
        /// levels as the longer side halves in whole, floor(log2 1920) = 10.
        TEST(RtxFsrFrameTest, thePyramidsCoverTheFrameInSixtyFourPixelTiles)
        {
            const FsrFrame::Pyramid pyramid = FsrFrame::pyramidFor({ 1920, 1080 });
            EXPECT_EQ(pyramid.mGroupsX, 30u);
            EXPECT_EQ(pyramid.mGroupsY, 17u);
            EXPECT_EQ(pyramid.mConstants.mWorkGroups, 510u);
            EXPECT_EQ(pyramid.mConstants.mMips, 10u);
            EXPECT_EQ(pyramid.mConstants.mRenderSize, Shaders::uvec2(1920, 1080));
        }

        /// **The half grid keeps a texel where a side halves to none**: 1921 / 2 = 960 and 1081 / 2 =
        /// 540 in whole, and ultra performance's one traced pixel at the smallest frame, 1 / 2 = 0,
        /// rounds up to one, as does either side alone.
        TEST(RtxFsrFrameTest, theHalfGridKeepsATexelWhereASideHalvesToNone)
        {
            const auto half = [](std::uint32_t width, std::uint32_t height) {
                const VkExtent2D extent = FsrFrame::halfOf({ width, height });
                return std::pair(extent.width, extent.height);
            };
            EXPECT_EQ(half(1921, 1081), std::pair(960u, 540u));
            EXPECT_EQ(half(2, 2), std::pair(1u, 1u));
            EXPECT_EQ(half(1, 1), std::pair(1u, 1u));
            EXPECT_EQ(half(1, 64), std::pair(1u, 32u));
            EXPECT_EQ(half(64, 1), std::pair(32u, 1u));
        }
    }
}
