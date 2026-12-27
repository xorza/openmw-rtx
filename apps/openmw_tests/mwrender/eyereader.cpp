#include <optional>
#include <string>
#include <string_view>

#include <gtest/gtest.h>

#include <osg/Matrixd>
#include <osg/Vec2f>

#include <apps/openmw/mwrender/rtx/frame/eyereader.hpp>
#include <apps/openmw/mwrender/sceneframe.hpp>
#include <components/rtx/frame/camera.hpp>
#include <components/rtx/options/frameextents.hpp>

namespace MWRender
{
    namespace
    {
        constexpr Rtx::FrameExtents sExtents{
            .mRenderWidth = 640, .mRenderHeight = 360, .mOutputWidth = 1280, .mOutputHeight = 720
        };

        EyeState eyeOf(const float fieldOfView, const float arms, const osg::Vec2f& shift = {})
        {
            EyeState eye;
            eye.mFieldOfView = fieldOfView;
            eye.mArmsFieldOfView = arms;
            eye.mProjectionShift = shift;
            return eye;
        }

        /// A view that looks along the world's +Y from (100, 200, 300).
        osg::Matrixd lookingNorth()
        {
            return osg::Matrixd::lookAt(osg::Vec3d(100, 200, 300), osg::Vec3d(100, 201, 300), osg::Vec3d(0, 0, 1));
        }

        /// **The eye is the camera's at the traced extent, and the arms' the same eye at their own field of view**: the
        /// world's image plane is as wide as its 90 degrees and the arms' as their 60, both at 640 by 360, and a
        /// script's shift moves the two pictures alike.
        TEST(RtxEyeReaderTest, theEyeIsTracedAtTheRenderedExtentAndTheArmsAtTheirOwnFieldOfView)
        {
            EyeReader reader;
            const osg::Vec2f shift(0.25f, -0.5f);
            const std::optional<Rtx::Viewpoint> read
                = reader.read(eyeOf(90.0f, 60.0f, shift), lookingNorth(), sExtents);
            ASSERT_TRUE(read.has_value());

            std::optional<Rtx::Viewpoint> world
                = Rtx::makeCameraFromView(lookingNorth(), 90.0f, 640, 360, Rtx::sNearPlane, Rtx::sFarPlane);
            ASSERT_TRUE(world.has_value());
            Rtx::shiftPicture(world->mEyes.mWorld, shift);
            const std::optional<Rtx::Shaders::Camera> arms = Rtx::cameraAtFieldOfView(world->mEyes.mWorld, 60.0f);
            ASSERT_TRUE(arms.has_value());

            EXPECT_EQ(read->mEye, world->mEye);
            EXPECT_EQ(read->mNear, Rtx::sNearPlane);
            EXPECT_EQ(read->mFar, Rtx::sFarPlane);
            EXPECT_EQ(read->mEyes.mWorld.mWidth, 640u);
            EXPECT_EQ(read->mEyes.mWorld.mHeight, 360u);
            EXPECT_EQ(read->mEyes.mWorld.mSpreadAngle, world->mEyes.mWorld.mSpreadAngle);
            EXPECT_EQ(read->mEyes.mArms.mSpreadAngle, arms->mSpreadAngle);
            EXPECT_NE(read->mEyes.mArms.mSpreadAngle, read->mEyes.mWorld.mSpreadAngle);
            EXPECT_EQ(read->mEyes.mWorld.mBasis.mCentre, world->mEyes.mWorld.mBasis.mCentre);
            EXPECT_EQ(read->mEyes.mArms.mBasis.mCentre, arms->mBasis.mCentre);

            const std::optional<Rtx::Viewpoint> unshifted = reader.read(eyeOf(90.0f, 60.0f), lookingNorth(), sExtents);
            ASSERT_TRUE(unshifted.has_value());
            EXPECT_NE(unshifted->mEyes.mWorld.mBasis.mCentre, read->mEyes.mWorld.mBasis.mCentre);
        }

        /// **A camera with no basis, and a field of view of no picture, are refused**, the world's and the arms' each
        /// on its own, and the next good camera is read.
        TEST(RtxEyeReaderTest, aCameraOfNoPictureIsRefusedAndTheNextIsRead)
        {
            EyeReader reader;
            EXPECT_FALSE(reader.read(eyeOf(90.0f, 60.0f), osg::Matrixd::scale(0, 0, 0), sExtents).has_value());
            EXPECT_FALSE(reader.read(eyeOf(0.0f, 60.0f), lookingNorth(), sExtents).has_value());
            EXPECT_FALSE(reader.read(eyeOf(180.0f, 60.0f), lookingNorth(), sExtents).has_value());
            EXPECT_FALSE(reader.read(eyeOf(90.0f, 0.0f), lookingNorth(), sExtents).has_value());
            EXPECT_TRUE(reader.read(eyeOf(90.0f, 60.0f), lookingNorth(), sExtents).has_value());
        }
    }
}
