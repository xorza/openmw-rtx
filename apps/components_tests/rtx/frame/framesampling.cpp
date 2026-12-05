#include <cstdint>

#include <gtest/gtest.h>

#include <osg/Vec2f>
#include <osg/Vec3f>

#include <components/rtx/frame/camera.hpp>
#include <components/rtx/frame/frameoptions.hpp>
#include <components/rtx/frame/framesampling.hpp>
#include <components/rtx/frame/reconstruction.hpp>
#include <components/rtx/frame/renderprofile.hpp>
#include <components/rtx/frame/surfaceview.hpp>
#include <components/rtx/scene/mesh.hpp>
#include <components/rtx/shaders/gbuffer.h>
#include <components/rtx/shaders/scene.h>
#include <components/rtx/shaders/visibility.h>

namespace Rtx
{
    namespace
    {
        /// A statement as a builder leaves it: a camera and the frame's index, and nothing sampled.
        Shaders::VisibilityConstants stated()
        {
            Shaders::VisibilityConstants frame{};
            frame.mEyes.mWorld.mBasis.mRight = osg::Vec3f(2.0f, 0.0f, 0.0f);
            frame.mEyes.mWorld.mBasis.mUp = osg::Vec3f(0.0f, 0.0f, 1.0f);
            frame.mEyes.mArms = frame.mEyes.mWorld;
            frame.mEyes.mArms.mBasis.mRight = osg::Vec3f(3.0f, 0.0f, 0.0f);
            frame.mOrigin = osg::Vec3f(10.0f, 20.0f, 30.0f);
            frame.mFrame = 4;
            frame.mRayMask = Shaders::MASK_FIRST_PERSON;
            return frame;
        }

        /// **The profile answers what the frame did not ask**, the surface view among them, rather than
        /// the host reading it back off the renderer to hand in again — where a frame that forgot would
        /// trace what nobody asked.
        TEST(RtxFrameSamplingTest, theProfileAnswersWhatTheFrameDidNotAsk)
        {
            const RenderProfile profile{ .mLitEnvironmentMaps = true, .mShow = SurfaceView::Albedo };

            const Shaders::VisibilityConstants played
                = sampleFrame(stated(), FrameOptions{}, profile, Reconstruction{}, InstanceCounts{}, nullptr);
            EXPECT_EQ(played.mShow, static_cast<std::uint32_t>(SurfaceView::Albedo));
            EXPECT_EQ(played.mLitEnvironmentMaps, 1u);
            EXPECT_EQ(
                sampleFrame(stated(), FrameOptions{}, RenderProfile{}, Reconstruction{}, InstanceCounts{}, nullptr)
                    .mLitEnvironmentMaps,
                0u)
                << "the setting's default";

            // And the frame's own ask stands over it, which is how a test of one input asks for it.
            const Shaders::VisibilityConstants asked = sampleFrame(stated(),
                FrameOptions{ .mShow = SurfaceView::Shaded }, profile, Reconstruction{}, InstanceCounts{}, nullptr);
            EXPECT_EQ(asked.mShow, static_cast<std::uint32_t>(SurfaceView::Shaded));
        }

        /// Every field the sampling writes comes from the sampling, and each from the input that
        /// decides it.
        ///
        /// By hand: the reconstruction's jitter is Halton's at the frame's index plus one, bases two
        /// and three, centred — index five is (1/2 + 1/8, 2/3 + 1/9) less a half, (0.125, 0.27778). The
        /// arms' plane is three wide against the eye's two, so the spread is 1.5 across and one up.
        /// The eye moved three along x since the frame before, which its teller says and no block does: two
        /// blocks may be laid about two origins.
        TEST(RtxFrameSamplingTest, everySampledFieldComesFromWhatDecidesIt)
        {
            const Reconstruction jittering{
                .mJitter = true,
                .mLevelBias = -0.5f,
                .mNoise = NoiseSource::WhiteHash,
                .mSampling = { .mShadowFloor = 0.125f, .mLampCandidates = 3u },
                .mSoftEdgeDither = true,
            };
            const InstanceCounts counts{ .mFirstPerson = 1 };
            Shaders::VisibilityConstants before = stated();
            before.mEyes.mWorld.mBasis.mForward = osg::Vec3f(0.0f, 1.0f, 0.0f);
            before.mEyes.mWorld.mJitter = osg::Vec2f(0.375f, -0.125f);
            const FrameBefore previous{ .mBlock = before, .mEyeMotion = osg::Vec3f(3.0f, 0.0f, 0.0f) };

            const Shaders::VisibilityConstants sampled
                = sampleFrame(stated(), FrameOptions{}, RenderProfile{}, jittering, counts, &previous);

            EXPECT_EQ(sampled.mEyes.mWorld.mJitter, haltonJitter(4));
            EXPECT_FLOAT_EQ(sampled.mEyes.mWorld.mJitter.x(), 0.125f);
            EXPECT_NEAR(sampled.mEyes.mWorld.mJitter.y(), 7.0f / 9.0f - 0.5f, 1e-6f);
            EXPECT_EQ(sampled.mEyes.mArms.mJitter, sampled.mEyes.mWorld.mJitter)
                << "the arms sample where the eye does";

            // Under an upscaler's period the index wraps: frame four of three phases is phase one,
            // Halton's second term less a half, (1/4, 2/3) - 1/2 = (-0.25, 0.16667).
            Reconstruction cycling = jittering;
            cycling.mJitterPhases = 3;
            const Shaders::VisibilityConstants wrapped
                = sampleFrame(stated(), FrameOptions{}, RenderProfile{}, cycling, counts, &previous);
            EXPECT_EQ(wrapped.mEyes.mWorld.mJitter, haltonJitter(1));
            EXPECT_FLOAT_EQ(wrapped.mEyes.mWorld.mJitter.x(), -0.25f);
            EXPECT_NEAR(wrapped.mEyes.mWorld.mJitter.y(), 2.0f / 3.0f - 0.5f, 1e-6f);
            EXPECT_EQ(sampled.mNoise, Shaders::NOISE_WHITE_HASH);
            EXPECT_EQ(sampled.mLevelBias, -0.5f);
            EXPECT_EQ(sampled.mSoftEdgeDither, 1u) << "a world's frames are averaged";
            EXPECT_EQ(sampled.mPaneTracks, 1u)
                << "nothing filters, so nothing keeps the pane filter's tracks a texel wide";
            Reconstruction upscalerFilters = jittering;
            upscalerFilters.mFilter = LightFilter::Upscaler;
            EXPECT_EQ(
                sampleFrame(stated(), FrameOptions{}, RenderProfile{}, upscalerFilters, counts, &previous).mPaneTracks,
                0u)
                << "the upscaler filters, and no pane filter reads the tracks";
            Reconstruction cut = jittering;
            cut.mSoftEdgeDither = false;
            EXPECT_EQ(
                sampleFrame(stated(), FrameOptions{}, RenderProfile{}, cut, counts, &previous).mSoftEdgeDither, 0u)
                << "a run that names the dither off cuts a world's soft edges as a picture's";
            EXPECT_EQ(sampled.mShadowFloor, 0.125f) << "the run's floor";
            EXPECT_EQ(sampled.mLampCandidates, 3u) << "the run's candidates";
            EXPECT_EQ(sampled.mArmsSpread, osg::Vec2f(1.5f, 1.0f));
            EXPECT_EQ(sampled.mUnitRight, osg::Vec3f(1.0f, 0.0f, 0.0f)) << "a right of two, taken unit";
            EXPECT_EQ(sampled.mUnitUp, osg::Vec3f(0.0f, 0.0f, 1.0f));
            EXPECT_EQ(sampled.mArmsInFrame, 1u);
            EXPECT_EQ(sampled.mCameraMotion, osg::Vec3f(3.0f, 0.0f, 0.0f));
            EXPECT_EQ(sampled.mPrevious.mForward, osg::Vec3f(0.0f, 1.0f, 0.0f));
            EXPECT_EQ(sampled.mPreviousJitter, osg::Vec2f(0.375f, -0.125f)) << "where the frame before sampled";

            // **What the next frame is handed of this one is where it sampled**, and the eyes where the
            // caller put them: the statement's jitter is nought, this frame's is Halton's fifth.
            const Shaders::VisibilityConstants kept = previousOf(stated(), sampled);
            EXPECT_EQ(kept.mEyes.mWorld.mJitter, haltonJitter(4));
            EXPECT_EQ(kept.mOrigin, stated().mOrigin);
            EXPECT_EQ(kept.mEyes.mWorld.mBasis.mForward, stated().mEyes.mWorld.mBasis.mForward);
            Shaders::VisibilityConstants next = stated();
            next.mFrame = 5;
            const FrameBefore keptBefore{ .mBlock = kept, .mEyeMotion = osg::Vec3f() };
            EXPECT_EQ(
                sampleFrame(next, FrameOptions{}, RenderProfile{}, jittering, counts, &keptBefore).mPreviousJitter,
                haltonJitter(4))
                << "the next frame's previous jitter is this frame's";

            // What the statement carried passes through untouched.
            EXPECT_EQ(sampled.mOrigin, stated().mOrigin);
            EXPECT_EQ(sampled.mFrame, 4u);

            // A picture has no frame before it and moves nothing, and a reconstruction that does
            // not jitter samples the centre unless the frame states an offset of its own.
            const Shaders::VisibilityConstants picture
                = sampleFrame(stated(), FrameOptions{}, RenderProfile{}, Reconstruction{}, counts, nullptr);
            EXPECT_EQ(picture.mEyes.mWorld.mJitter, osg::Vec2f());
            EXPECT_EQ(picture.mCameraMotion, osg::Vec3f());
            EXPECT_EQ(picture.mPreviousJitter, picture.mEyes.mWorld.mJitter) << "no frame before it but itself";
            EXPECT_EQ(picture.mNoise, Shaders::NOISE_BLUE_TILE);
            EXPECT_EQ(picture.mSoftEdgeDither, 0u) << "a picture stands alone, so the eye cuts its soft edges";
            EXPECT_EQ(picture.mPaneTracks, 1u);
            EXPECT_EQ(picture.mShadowFloor, Shaders::SHADOW_DRAW_FLOOR) << "and draws its bits by the default floor";
            EXPECT_EQ(picture.mLampCandidates, Shaders::LAMP_CANDIDATES) << "and its lamps by the default count";

            EXPECT_EQ(picture.mBounceRays, 1u) << "and traces one bounce ray";
            EXPECT_EQ(picture.mBounceShare, 1.0f) << "worth the whole of the pixel's bounce";

            Reconstruction several;
            several.mSampling.mBounceRays = 3;
            const Shaders::VisibilityConstants traced
                = sampleFrame(stated(), FrameOptions{}, RenderProfile{}, several, counts, nullptr);
            EXPECT_EQ(traced.mBounceRays, 3u);
            EXPECT_EQ(traced.mBounceShare, 1.0f / 3.0f) << "each ray a third of the pixel's bounce";

            several.mSampling.mIndirect = false;
            const Shaders::VisibilityConstants unbounced
                = sampleFrame(stated(), FrameOptions{}, RenderProfile{}, several, counts, nullptr);
            EXPECT_EQ(unbounced.mBounceRays, 0u) << "off traces no bounce ray, whatever the slider holds";
            EXPECT_EQ(unbounced.mBounceShare, 0.0f) << "and no ray is worth anything";

            const Shaders::VisibilityConstants offset = sampleFrame(stated(),
                FrameOptions{ .mJitter = osg::Vec2f(0.25f, 0.0f) }, RenderProfile{}, Reconstruction{}, counts, nullptr);
            EXPECT_EQ(offset.mEyes.mWorld.mJitter, osg::Vec2f(0.25f, 0.0f));
        }
    }
}
