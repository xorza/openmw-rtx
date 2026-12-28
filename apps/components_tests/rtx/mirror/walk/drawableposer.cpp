#include <cstdint>
#include <vector>

#include <gtest/gtest.h>

#include <osg/BoundingBox>
#include <osg/BoundingSphere>
#include <osg/CopyOp>
#include <osg/Drawable>
#include <osg/FrameStamp>
#include <osg/Geometry>
#include <osg/Group>
#include <osg/Matrix>
#include <osg/MatrixTransform>
#include <osg/Vec3d>
#include <osg/ref_ptr>
#include <osgUtil/IntersectionVisitor>
#include <osgUtil/LineSegmentIntersector>
#include <osgUtil/UpdateVisitor>

#include <apps/components_tests/rtx/support/graph.hpp>
#include <components/rtx/mirror/reading/mirrorpass.hpp>
#include <components/rtx/mirror/walk/drawableposer.hpp>
#include <components/rtx/mirror/walk/posecull.hpp>
#include <components/sceneutil/morphgeometry.hpp>
#include <components/sceneutil/riggeometry.hpp>
#include <components/sceneutil/skeleton.hpp>

namespace Rtx
{
    namespace
    {
        /// A unit quad bound rigidly to one bone, with a bound sphere around it so that an
        /// intersector reaches the rig wherever the bone takes it.
        struct Rig
        {
            osg::ref_ptr<SceneUtil::Skeleton> mSkeleton = new SceneUtil::Skeleton;
            osg::ref_ptr<osg::MatrixTransform> mBone = new osg::MatrixTransform;
            osg::ref_ptr<SceneUtil::RigGeometry> mRig = new SceneUtil::RigGeometry;

            Rig()
            {
                mBone->setName("bone");
                mSkeleton->addChild(mBone);

                mRig->setBoneInfo({ SceneUtil::RigGeometry::BoneInfo{ .mName = "bone",
                    .mBoundSphere = osg::BoundingSpheref(osg::Vec3f(0.5f, 0.5f, 0.0f), 1.0f),
                    .mInvBindMatrix = osg::Matrixf::identity() } });
                mRig->setInfluences(std::vector<SceneUtil::RigGeometry::BoneWeights>(
                    4, SceneUtil::RigGeometry::BoneWeights{ { 0, 1.0f } }));
                mRig->setSourceGeometry(Testing::makeQuad());

                osg::ref_ptr<osg::Group> holder = new osg::Group;
                holder->addChild(mRig);
                mSkeleton->addChild(holder);
            }

            /// Moves the bone `along` x and runs the update the game runs before a ray is cast.
            void moveTo(float along, std::uint32_t traversal)
            {
                mBone->setMatrix(osg::Matrix::translate(along, 0.0, 0.0));
                osgUtil::UpdateVisitor visitor;
                visitor.setTraversalNumber(traversal);
                mSkeleton->accept(visitor);
            }

            /// Whether a ray straight down through the middle of where the quad stands at `along`
            /// meets it.
            bool hitAt(float along)
            {
                osg::ref_ptr<osgUtil::LineSegmentIntersector> intersector = new osgUtil::LineSegmentIntersector(
                    osg::Vec3d(double{ along } + 0.5, 0.5, 5.0), osg::Vec3d(double{ along } + 0.5, 0.5, -5.0));
                osgUtil::IntersectionVisitor visitor(intersector);
                mSkeleton->accept(visitor);
                return intersector->containsIntersections();
            }
        };

        /// **A ray meets the body where the picture shows it, and the body is posed once a frame.**
        /// A bone moved ten units along x carries the quad there, and with nothing posed the ray
        /// meets nothing: the rig's own copy holds the bind pose at the origin. Posed, the ray at
        /// ten meets it. The bone moved on to twenty and posed again in the same frame stays at
        /// ten, so the ray at twenty meets nothing; the next frame poses it there.
        TEST(RtxDrawablePoserTest, aRayMeetsTheBodyWhereThePictureShowsItAndABodyIsPosedOnceAFrame)
        {
            Rig rig;
            rig.moveTo(10.0f, 1);
            ASSERT_FALSE(rig.hitAt(10.0f)) << "the bind pose stands at the origin";
            EXPECT_FALSE(rig.hitAt(0.0f)) << "and outside the bound the update moved";

            Traversals traversals;
            DrawablePoser poser(traversals);
            osg::ref_ptr<osg::FrameStamp> frame = new osg::FrameStamp;
            frame->setFrameNumber(1);

            poser.pose(*rig.mRig, *frame);
            EXPECT_TRUE(rig.hitAt(10.0f)) << "posed where the bone took it";

            rig.moveTo(20.0f, 2);
            poser.pose(*rig.mRig, *frame);
            EXPECT_FALSE(rig.hitAt(20.0f)) << "posed twice in one frame";

            frame->setFrameNumber(2);
            poser.pose(*rig.mRig, *frame);
            EXPECT_TRUE(rig.hitAt(20.0f)) << "and posed again on the next";
        }

        /// **A body no update reached yet is left in its bind pose, as the rasterizer leaves it**: a
        /// part the game attached in this frame's logic binds its skeleton in the frame's update
        /// traversal, and a ray cast before that meets the copy it was made with. Posed then, the rig
        /// searched a path that holds itself alone, found no skeleton, and logged two errors.
        TEST(RtxDrawablePoserTest, aBodyNoUpdateReachedIsLeftInItsBindPoseAndNothingIsLogged)
        {
            Rig rig;
            rig.mBone->setMatrix(osg::Matrix::translate(10.0, 0.0, 0.0));

            Traversals traversals;
            DrawablePoser poser(traversals);
            osg::ref_ptr<osg::FrameStamp> frame = new osg::FrameStamp;
            frame->setFrameNumber(1);

            testing::internal::CaptureStdout();
            poser.pose(*rig.mRig, *frame);
            EXPECT_EQ(testing::internal::GetCapturedStdout(), "");
            EXPECT_FALSE(rig.hitAt(10.0f)) << "posed with no update to bind it";

            rig.moveTo(10.0f, 1);
            frame->setFrameNumber(2);
            poser.pose(*rig.mRig, *frame);
            EXPECT_TRUE(rig.hitAt(10.0f)) << "posed once an update bound it";
        }

        /// A pose's cull that keeps the bounds of the geometry a drawable hands it to draw.
        struct BoundsCull final : PoseCull
        {
            osg::BoundingBox mBounds;

            void apply(osg::Drawable& posed) override { mBounds = posed.getBoundingBox(); }
        };

        /// **The geometry a body is first posed into stands at the bounds its updates had come to**: an update
        /// writes a rig's bounds to the geometries it poses into only when they change, so one made at the first
        /// cull takes them as they stand. A bone at ten along x carries its sphere of radius one about (0.5, 0.5, 0)
        /// to a box from 9.5 to 11.5, which the geometry handed to the cull states as the rig does.
        TEST(RtxDrawablePoserTest, aGeometryFirstPosedIntoStandsAtTheBoundsItsBodyHadComeTo)
        {
            Rig rig;
            rig.moveTo(10.0f, 1);
            BoundsCull cull;
            cull.setTraversalNumber(2);
            rig.mRig->accept(cull);
            ASSERT_TRUE(cull.mBounds.valid()) << "a geometry made without its body's bounds";
            EXPECT_EQ(cull.mBounds.xMin(), 9.5f);
            EXPECT_EQ(cull.mBounds.xMax(), 11.5f);
            EXPECT_EQ(cull.mBounds._min, rig.mRig->getBoundingBox()._min);
            EXPECT_EQ(cull.mBounds._max, rig.mRig->getBoundingBox()._max);
        }

        /// **A body holds no copy of its source until a cull poses it**: the two geometries a skinned or a morphed
        /// drawable poses into by turns each hold its source, so the source's two holders, the test and the
        /// drawable, become four at the first pose and not before. A model's template is never posed, and neither
        /// is an instance the trace skins on the device, a copy of which adds the one holder; each held two copies
        /// of its source's vertices for nothing. Unposed, a ray meets the source, which is the bind pose the copy
        /// held.
        TEST(RtxDrawablePoserTest, aBodyHoldsNoCopyOfItsSourceUntilItIsPosed)
        {
            Traversals traversals;
            DrawablePoser poser(traversals);
            osg::ref_ptr<osg::FrameStamp> frame = new osg::FrameStamp;
            frame->setFrameNumber(1);

            Rig rig;
            const osg::ref_ptr<osg::Geometry> skin = rig.mRig->getSourceGeometry();
            EXPECT_EQ(skin->referenceCount(), 2) << "a rig that copied its source when it was given it";
            {
                const osg::ref_ptr<SceneUtil::RigGeometry> instance
                    = osg::clone(rig.mRig.get(), osg::CopyOp::SHALLOW_COPY);
                EXPECT_EQ(skin->referenceCount(), 3) << "an instance that copied its source when it was made";
            }
            rig.moveTo(0.0f, 1);
            EXPECT_TRUE(rig.hitAt(0.0f)) << "unposed, a ray meets the source";
            EXPECT_EQ(skin->referenceCount(), 2) << "an update or a ray that made the copies";
            poser.pose(*rig.mRig, *frame);
            EXPECT_EQ(skin->referenceCount(), 4) << "the two geometries it poses into";
            EXPECT_TRUE(rig.hitAt(0.0f)) << "posed where it was bound";

            const osg::ref_ptr<osg::Geometry> face = Testing::makeQuad();
            osg::ref_ptr<SceneUtil::MorphGeometry> morph = new SceneUtil::MorphGeometry;
            morph->setSourceGeometry(face);
            morph->addMorphTarget(new osg::Vec3Array(*static_cast<const osg::Vec3Array*>(face->getVertexArray())));
            const auto hit = [&] {
                osg::ref_ptr<osgUtil::LineSegmentIntersector> intersector
                    = new osgUtil::LineSegmentIntersector(osg::Vec3d(0.5, 0.5, 5.0), osg::Vec3d(0.5, 0.5, -5.0));
                osgUtil::IntersectionVisitor visitor(intersector);
                morph->accept(visitor);
                return intersector->containsIntersections();
            };
            EXPECT_EQ(face->referenceCount(), 2) << "a morph that copied its source when it was given it";
            EXPECT_TRUE(hit()) << "unposed, a ray meets the source";
            EXPECT_EQ(face->referenceCount(), 2) << "a ray that made the copies";
            poser.pose(*morph, *frame);
            EXPECT_EQ(face->referenceCount(), 4) << "the two geometries it poses into";
            EXPECT_TRUE(hit()) << "posed where its one target holds it";
        }
    }
}
