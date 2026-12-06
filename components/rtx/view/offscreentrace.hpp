#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <span>

#include <osg/Matrixd>
#include <osg/Node>
#include <osg/Vec4f>
#include <osg/ref_ptr>

#include <components/rtx/frame/camera.hpp>
#include <components/rtx/mirror/walkcontext.hpp>
#include <components/rtx/renderer/frameimage.hpp>
#include <components/rtx/renderer/picturerenderer.hpp>
#include <components/rtx/renderer/sceneuploader.hpp>
#include <components/rtx/renderer/slot.hpp>
#include <components/sceneutil/offscreenframing.hpp>

#include "viewscene.hpp"

namespace osg
{
    class FrameStamp;
}

namespace Rtx
{
    class Residency;
    class PoseCull;
    class PoseUpdate;
    class Released;
    class SceneDesc;
    class SceneIdentities;
    class SceneExtractor;

    /// What a picture traced from somewhere other than the eye is asked for, once, when it is
    /// made. What changes between redraws — the view and the extent — is asked of the trace.
    struct ViewRequest
    {
        /// The picture, in pixels. `OffscreenTrace::setExtent` may go on to fill less of it.
        std::uint32_t mWidth = 0;
        std::uint32_t mHeight = 0;

        /// Which classes the picture's camera draws, `Shaders::MASK_*`. A map tile leaves out the
        /// actors, the effects and the particles; a doll asks for every class.
        std::uint32_t mRayMask = 0;

        /// Whether the world's lamps light the picture: a map tile's do not.
        bool mLamps = true;

        /// How the picture is projected and where it is clipped.
        SceneUtil::Framing mFraming{};

        /// The only light there is, in the numbers a rasterizer's object shaders were written for. A
        /// Lambertian surface returns `albedo / pi * E * cos`, so the `E` equal to `albedo * diffuse` at
        /// `cos = 1` is `diffuse * pi`. `mDirection` is normalised on the way in.
        SceneUtil::FlatLight mLight{};

        /// What the picture is left as where nothing was hit. An alpha below one is the whole of
        /// "the picture stops here".
        osg::Vec4f mClear{};

        /// Which end of the picture the trace writes first — a delivery convention: `MWRender::
        /// OffscreenView::getTexture` promises rows bottom-first, as an OpenGL render-to-texture
        /// produces, and a file wants them the other way. Flipping the camera's up vector costs nothing.
        RowOrder mRowOrder = RowOrder::TopFirst;

        /// A subtree assembled for this picture alone, or null for a picture of the world the
        /// renderer already holds — for which nothing is mirrored, so one taken before the first
        /// frame is a picture of nothing.
        osg::Node* mSubject = nullptr;

        /// Which nodes the walk of the subject may descend into, AND-ed at every node.
        osg::Node::NodeMask mSubjectMask = ~0u;
    };

    /// One picture traced from somewhere other than the eye: an inventory doll, a map tile. The trace
    /// writes straight into a slot of the renderer's GUI texture table, so the picture is never a
    /// framebuffer and never in main memory unless somebody asks for a copy (`takeCopy`). A picture of
    /// the world traces against the scene the renderer holds; a picture of a subject
    /// (`ViewRequest::mSubject`) is of a group mirrored into a scene of its own and walked again
    /// whenever it is asked for. The slot is handed to `traceInto` rather than owned here, so the
    /// harness can draw a doll with no GUI under it.
    /// **What a picture is made within**, the renderer's own, each of which outlives every picture: references, so
    /// none can be made before the residency and the feed exist.
    struct PictureHost
    {
        PictureRenderer& mRenderer;

        /// What decides what stands of a subject's scene, as of the world's.
        Residency& mResidency;

        /// Where a subject's texels come from.
        TextureFeed& mFeed;

        /// Where a subject's scene takes its identity from.
        SceneIdentities& mIdentities;

        /// What the subject's walk shares with every other walk on the thread (`WalkContext`): the traversal
        /// numbers (a subtree two walks reach would otherwise be run by whichever got there first and frozen for
        /// the other), the content's caches, so a doll counts into the world's figures, and the layout of the
        /// `_spec` maps.
        WalkContext& mWalks;
    };

    class OffscreenTrace
    {
    public:
        OffscreenTrace(const PictureHost& host, const ViewRequest& request);

        /// Out of line because `SceneDesc`, `SceneExtractor` and the update visitor are only forward
        /// declared here.
        ~OffscreenTrace();

        /// Where the picture is taken from. Takes effect on the next trace.
        void setView(const osg::Matrixd& view);

        /// Fill only this much of the picture, from its top-left corner, and leave the rest at the
        /// clear colour. Clamped to the size this was made at. For the inventory doll, whose window
        /// resizes while the texture behind it does not.
        void setExtent(std::uint32_t width, std::uint32_t height);

        bool isOfWorld() const { return mSubject == nullptr; }

        /// The size the picture was made at: the texture's, whatever `setExtent` fills of it.
        std::uint32_t getWidth() const { return mRequest.mWidth; }

        /// How the picture is projected, as it was asked for, and where it is taken from, as
        /// `setView` last said: what says which piece of the world a tile is a picture of.
        const SceneUtil::Framing& getFraming() const { return mRequest.mFraming; }
        const osg::Matrixd& getView() const { return mView; }
        std::uint32_t getHeight() const { return mRequest.mHeight; }

        /// The mirror of the subject, or null for a picture of the world — which has no scene of its
        /// own, and traces against the one the frame's own walk built.
        const SceneDesc* getScene() const;

        /// Poses the subject, mirrors it and hands it to the renderer, and answers whether the
        /// result has anything in it. Nothing at all, and true, for a picture of the world.
        ///
        /// @param posing what the update traversal runs on — the caller's own drawing clock, because a
        ///        skeleton keeps the last number it saw and a stood-still clock would move the doll's
        ///        bones once and never again.
        /// @param releasing what the sweep lets go of goes into, for the caller to hand to the queue
        ///        the world's goes to, so a doll's retired parts are not destroyed on the frame thread.
        bool rebuildSubject(const osg::FrameStamp& posing, Released& releasing);

        /// Whether the subject's scene holds room up (`Residency::holdsRoom`), so whoever holds this hands it over
        /// though its picture is not drawn; never, for a picture of the world, whose scene the world hands over.
        bool holdsRoom() const;

        /// Whether residency still owes the subject's scene what it plans, a texture on its way among it, which a
        /// picture drawn again once it stands stands with; for a picture of the world, whether the world's shown
        /// content still waits.
        bool awaitsImages() const;

        /// Whether a trace leaves a copy of its picture for `takeCopy`.
        enum class Copy : std::uint8_t
        {
            None,
            Kept,
        };

        /// Traces the picture into `texture`, a slot from `Renderer::addGuiTexture`, and leaves a
        /// copy for `takeCopy` where `copy` asks for one. Whether it recorded the picture: false
        /// where the camera could not be described or the renderer recorded nothing.
        bool traceInto(GuiSlot texture, Copy copy);

        /// The copy the last `traceInto(texture, Copy::Kept)` left, into `into`, or false while the
        /// trace that leaves it has not landed — `PictureRenderer::takeGuiCopy`, through the renderer
        /// this traces with, so a view reaches no further than its own trace for its picture.
        bool takeCopy(GuiSlot texture, std::span<std::uint8_t> into) const;

        /// What is at this point of the picture, in normalised device coordinates, as the path through
        /// the subject to whatever was hit. Nothing for a picture of the world, or before the first
        /// `rebuildSubject`. On the processor and against the graph, because the caller wants a node
        /// path to ask the animation which equipment slot that was; the ray is the one the trace would
        /// have sent. The one place a skinned body is still posed on the processor: the drawable's own
        /// copy holds the bind pose, so the subject is updated and culled once per pick.
        bool pick(float x, float y, osg::NodePath& hit);

    private:
        /// The camera this picture is taken with, as the trace takes it. What `traceInto` traces
        /// with and what `pick` builds its ray from, so the two cannot disagree. Nothing for a view
        /// with no basis, which neither can use.
        std::optional<Viewpoint> describeCamera() const;

        const PictureHost mHost;

        /// Everything a picture of its own subject needs, and a picture of the world has none of:
        /// `mSubject` being null is the whole of what "this is a picture of the world" means.
        struct Subject
        {
            /// Out of line with the destructor, because a constructor that unwinds needs the
            /// forward-declared types complete too.
            Subject() = default;
            ~Subject();

            /// Not const, because a picture is taken by changing it: the update traversal poses
            /// the subject and the intersection visitor walks it, and both take a mutable node.
            osg::ref_ptr<osg::Node> mNode;

            /// The mirror of it, and the extractor that fills it.
            std::unique_ptr<SceneDesc> mScene;
            std::unique_ptr<SceneExtractor> mExtractor;

            /// Its own, because the only state one carries between calls is the clock it is given. The
            /// camera callback the game hangs on a doll's subtree finds the head to look at in an update
            /// traversal, so a picture drawn between frames has to run one.
            std::unique_ptr<PoseUpdate> mUpdate;

            /// The cull traversal `pick` poses the subject with, and the clock it and the update
            /// before it read. Made once, because a cull carries a state graph and a render stage;
            /// the stamp is a copy of the last `rebuildSubject`'s, so a pick poses at the time the
            /// picture was taken.
            std::unique_ptr<PoseCull> mPose;
            osg::ref_ptr<osg::FrameStamp> mPoseStamp;

            /// A doll takes the same three branches a cell does, so a race-creation slider drag
            /// that redraws the same subject every frame is a placement rather than an acceleration
            /// structure and a texture array built from nothing sixty times a second.
            SceneUploader mUploader;

            /// The slot the renderer keeps this scene's acceleration structures in, given back
            /// with the subject.
            ViewScene mSlot;

            /// The traversal number the subject's update last ran at, which `rebuildSubject` hands
            /// the update traversal and the walk after it. A pick's own cull is dated after it.
            std::uint32_t mPosedFrame = 0;

            /// The world's clock at the last redraw, nothing before the first: what the subject's
            /// emitters are stepped by the gap from.
            std::optional<double> mPosedAt;
        };

        /// Null for a picture of the world, which traces against the scene the frame's own walk
        /// built.
        std::unique_ptr<Subject> mSubject;

        /// What this picture was asked for, as it was asked: its size is what `setExtent` is
        /// clamped against, and the camera is built from the rest at every trace.
        ViewRequest mRequest;

        osg::Matrixd mView;

        /// How much of the picture is filled, from its top-left corner.
        std::uint32_t mExtentWidth = 0;
        std::uint32_t mExtentHeight = 0;
    };
}
