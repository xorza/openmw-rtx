#include "offscreentrace.hpp"

#include <algorithm>
#include <cstdint>
#include <numbers>
#include <optional>
#include <variant>

#include <osg/FrameStamp>
#include <osg/Matrixd>
#include <osg/NodeVisitor>
#include <osg/Vec2f>
#include <osg/Vec3f>
#include <osgUtil/IntersectionVisitor>
#include <osgUtil/LineSegmentIntersector>

#include <components/rtx/frame/camera.hpp>
#include <components/rtx/image/colour.hpp>
#include <components/rtx/mirror/reading/released.hpp>
#include <components/rtx/mirror/walk/posecull.hpp>
#include <components/rtx/mirror/walk/poseupdate.hpp>
#include <components/rtx/mirror/walk/sceneextractor.hpp>
#include <components/rtx/scene/scenedesc.hpp>
#include <components/rtx/scene/slot.hpp>
#include <components/rtx/shaders/camera.h>

namespace Rtx
{
    namespace
    {
        osg::Vec3f irradianceOf(const osg::Vec4f& colour)
        {
            return decodeColour(colour) * std::numbers::pi_v<float>;
        }
    }

    OffscreenTrace::OffscreenTrace(const PictureHost& host, const ViewRequest& request)
        : mHost(host)
        , mRequest(request)
        , mExtentWidth(request.mWidth)
        , mExtentHeight(request.mHeight)
    {
        host.mRenderer.reservePicture(request.mWidth, request.mHeight);

        if (request.mSubject == nullptr)
            return;

        mSubject = std::make_unique<Subject>();

        Subject& held = *mSubject;
        held.mNode = request.mSubject;
        held.mScene = std::make_unique<SceneDesc>(host.mIdentities);
        held.mUpdate = std::make_unique<PoseUpdate>();
        held.mPose = std::make_unique<PoseCull>();
        held.mPoseStamp = new osg::FrameStamp;

        held.mSlot = ViewScene(host.mRenderer, host.mResidency, host.mFeed);

        held.mExtractor
            = std::make_unique<SceneExtractor>(*held.mScene, host.mWalks, sSubjectExtractorRoom, HoldTier::Forced);
        held.mExtractor->setTraversalMask(request.mSubjectMask);
        held.mPose->setFrameStamp(held.mPoseStamp);
    }

    OffscreenTrace::Subject::~Subject() = default;

    OffscreenTrace::~OffscreenTrace() = default;

    const SceneDesc* OffscreenTrace::getScene() const
    {
        return mSubject != nullptr ? mSubject->mScene.get() : nullptr;
    }

    void OffscreenTrace::setView(const osg::Matrixd& view)
    {
        mView = view;
    }

    void OffscreenTrace::setExtent(std::uint32_t width, std::uint32_t height)
    {
        mExtentWidth = std::clamp(width, 1u, mRequest.mWidth);
        mExtentHeight = std::clamp(height, 1u, mRequest.mHeight);
    }

    std::optional<Viewpoint> OffscreenTrace::describeCamera() const
    {
        const SceneUtil::Framing& framing = mRequest.mFraming;
        const auto* perspective = std::get_if<SceneUtil::Perspective>(&framing.mProjection);
        std::optional<Viewpoint> camera = perspective != nullptr
            ? makeCameraFromView(
                  mView, perspective->mFieldOfView, mExtentWidth, mExtentHeight, framing.mNear, framing.mFar)
            : makeOrthographicCameraFromView(mView, std::get<SceneUtil::Orthographic>(framing.mProjection).mWidth,
                  std::get<SceneUtil::Orthographic>(framing.mProjection).mHeight, mExtentWidth, mExtentHeight,
                  framing.mNear, framing.mFar);
        if (!camera.has_value())
            return std::nullopt;

        // `ViewRequest::mRowOrder` says why the GUI's copy comes out the other way up.
        if (mRequest.mRowOrder == RowOrder::BottomFirst)
            camera->mEyes.mWorld.mBasis.mUp = -camera->mEyes.mWorld.mBasis.mUp;

        return camera;
    }

    bool OffscreenTrace::holdsRoom() const
    {
        return mSubject != nullptr && mHost.mResidency.holdsRoom(mSubject->mSlot.get());
    }

    bool OffscreenTrace::awaitsImages() const
    {
        // What residency still owes the picture's scene, a texture still arriving, which a redraw stands once it has;
        // and for a picture of the world, what the world's shown content still waits on.
        if (mSubject == nullptr)
            return !mHost.mResidency.isSettled(SceneSlot::world(), HoldTier::Shown);
        return mHost.mResidency.owes(mSubject->mSlot.get());
    }

    bool OffscreenTrace::rebuildSubject(const osg::FrameStamp& posing, Released& releasing)
    {
        if (mSubject == nullptr)
            return true;

        // Posed here, because a subtree in no graph is reached by no traversal but this one: the camera
        // callback the game hangs on a doll's subtree, which finds the head to look at, runs in an update.
        Subject& subject = *mSubject;
        subject.mPosedFrame = posing.getFrameNumber();

        (*subject.mUpdate).reset();

        // `osg::NodeVisitor::setFrameStamp` takes a mutable pointer and stores it without writing
        // through it, which is the whole of why this is cast.
        subject.mUpdate->setFrameStamp(const_cast<osg::FrameStamp*>(&posing));
        subject.mUpdate->setTraversalNumber(subject.mPosedFrame);
        subject.mNode->accept(*subject.mUpdate);

        // Kept for `pick`, whose cull reads a clock of its own: the caller's stamp is the caller's
        // to reuse the moment this returns.
        *subject.mPoseStamp = posing;

        // Re-walked and not rebuilt, which the identity maps owning their keys make sound: between
        // redraws `NpcAnimation::updateParts` frees changed body parts and builds replacements, and the
        // allocator may put a new part exactly where a retired one was. A map keyed on the bare address
        // found the retired part's entry under the new part (a torn figure after a change of clothes);
        // a map that holds its key cannot be shown that address until it lets go.
        //
        // What a walk refills wholesale goes, as the world's frame does — the lights, the sprites and
        // the deformed meshes. Placements are reconciled in place; meshes and materials stay because
        // they are what the walk is trying not to read again.
        subject.mScene->clearPlacement();

        // The world's clock, which the update above posed by: an enchanted glow on the doll and a flame in
        // its hand run at the world's hour, as the rasterizer's preview runs them. Redrawn on a change
        // and not every frame, so emitters step by the gap since the last redraw, as `osgParticle` gets.
        const double posedAt = posing.getSimulationTime();
        const double step = subject.mPosedAt.has_value() ? posedAt - *subject.mPosedAt : 0.0;
        subject.mPosedAt = posedAt;
        subject.mExtractor->stepClock(posedAt, step);

        // The number the update above ran at, because a semi-active skeleton compares the walk's
        // `markReached` against it: told another, it stops moving its bones three redraws on. The pose
        // the walk reads is what the update left in the bones, handed to the device as rows; no cull
        // runs here and no traversal number gates it. And the picture's own eye, for whatever in the subject
        // turns to face one.
        subject.mExtractor->extract(*subject.mNode, osg::Matrixd::identity(), 0,
            WalkTold{ .mFrame = subject.mPosedFrame, .mEye = viewBasisOf(osg::Matrixd::inverse(mView)) });

        // The sweep is what takes the parts that came off. It is sound for the same reason it is
        // sound for the world: this walk is the whole of what this picture is of.
        subject.mExtractor->retire();

        releasing.keepAll(subject.mExtractor->getReleased());

        // It consumes the arrivals and ends the placement, so nothing here clears either.
        // A doll takes the same three branches a cell does, so a race-creation slider drag that redraws the same
        // subject every frame is a placement rather than an acceleration structure and a texture array built from
        // nothing sixty times a second.
        handScene(mHost.mRenderer,
            SceneHanding{ .mSlot = subject.mSlot.get(),
                .mScene = *subject.mScene,
                .mResidency = mHost.mResidency,
                .mFeed = mHost.mFeed });

        return subject.mScene->placements().getCounts().mPlaced > 0;
    }

    bool OffscreenTrace::traceInto(const GuiSlot texture, const Copy copy)
    {
        const std::optional<Viewpoint> camera = describeCamera();
        if (!camera.has_value())
            return false;

        // Where the light stands, unit, in the sense `ViewRequest::mLight` states it and the
        // trace takes it.
        osg::Vec3f sun = mRequest.mLight.mDirection;
        if (sun.length2() > 0.f)
            sun.normalize();

        const osg::Vec4f& clear = mRequest.mClear;
        return mHost.mRenderer.traceGuiTexture(texture,
            mSubject != nullptr ? mSubject->mSlot.get() : SceneSlot::world(), *camera,
            GuiTraceOptions{
                .mClear = { clear.r(), clear.g(), clear.b(), clear.a() },
                .mReadBack = copy == Copy::Kept,
                .mRayMask = mRequest.mRayMask,
                .mLamps = mRequest.mLamps,
                .mLight = PictureLight{ .mDirection = sun,
                    .mIrradiance = irradianceOf(mRequest.mLight.mDiffuse),
                    .mAmbient = irradianceOf(mRequest.mLight.mAmbient) },
            });
    }

    bool OffscreenTrace::takeCopy(const GuiSlot texture, const std::span<std::uint8_t> into) const
    {
        return mHost.mRenderer.takeGuiCopy(texture, into);
    }

    bool OffscreenTrace::pick(float x, float y, osg::NodePath& hit)
    {
        if (mSubject == nullptr)
            return false;

        // Nothing is picked off a picture not yet taken.
        Subject& subject = *mSubject;
        if (!subject.mPosedAt.has_value())
            return false;

        const std::optional<Viewpoint> camera = describeCamera();
        if (!camera.has_value())
            return false;

        // The trace's own rule, so a picture framed orthographically is picked along its parallel rays and
        // not fanned out from its eye: near plane to far, which a ray reaches at the distance its slant
        // from the forward stretches it to.
        const Shaders::Ray ray = Shaders::rayAcross(camera->mEyes.mWorld, osg::Vec2f(x, y));
        const osg::Vec3d from = (camera->mEye + osg::Vec3d(ray.mOffset)).fromOrigin();
        osg::Vec3f forward = camera->mEyes.mWorld.mBasis.mForward;
        forward.normalize();
        const float slant = ray.mDirection * forward;

        osg::ref_ptr<osgUtil::LineSegmentIntersector> intersector = new osgUtil::LineSegmentIntersector(
            osgUtil::Intersector::MODEL, from + osg::Vec3d(ray.mDirection * (mRequest.mFraming.mNear / slant)),
            from + osg::Vec3d(ray.mDirection * (mRequest.mFraming.mFar / slant)));
        intersector->setIntersectionLimit(osgUtil::LineSegmentIntersector::LIMIT_NEAREST);

        // Posed here, on the processor, because the intersection reads the drawable's own copy:
        // `SceneUtil::RigGeometry` and `MorphGeometry` skin inside a cull and answer an intersection with
        // the last cull's result, so without this the click would land on the bind pose. A number from
        // the shared sequence, because both refuse to move for one they have seen.
        const std::uint32_t posed = mHost.mWalks.mTraversals.next();
        subject.mPoseStamp->setFrameNumber(posed);

        // **Updated before it is posed, as a frame is**: a part `NpcAnimation::updateParts` attached since
        // the last redraw binds its skeleton in an update traversal, and culled before one it found none
        // and logged so. At the picture's own clock, so what was shown stands where it stood.
        (*subject.mUpdate).reset();
        subject.mUpdate->setFrameStamp(subject.mPoseStamp.get());
        subject.mUpdate->setTraversalNumber(posed);
        subject.mNode->accept(*subject.mUpdate);

        subject.mPose->setTraversalNumber(posed);
        subject.mNode->accept(*subject.mPose);

        osgUtil::IntersectionVisitor visitor(intersector);
        visitor.setTraversalMode(osg::NodeVisitor::TRAVERSE_ACTIVE_CHILDREN);

        // The number the pose was written at, so a skinned mesh hands over the buffer that cull
        // wrote rather than the one it will be posed into next.
        visitor.setTraversalNumber(posed);

        subject.mNode->accept(visitor);

        if (!intersector->containsIntersections())
            return false;

        hit = intersector->getFirstIntersection().nodePath;
        return true;
    }
}
