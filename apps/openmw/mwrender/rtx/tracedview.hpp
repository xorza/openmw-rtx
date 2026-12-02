#pragma once

#include <cstdint>
#include <optional>

#include <osg/Matrixd>
#include <osg/Node>
#include <osg/Vec2f>
#include <osg/ref_ptr>

#include <apps/openmw/mwrender/offscreenview.hpp>
#include <components/myguirtx/rendermanager.hpp>
#include <components/rtx/mirror/walkcontext.hpp>
#include <components/rtx/scene/sceneidentities.hpp>
#include <components/rtx/view/offscreentrace.hpp>

namespace osg
{
    class FrameStamp;
    class Image;
}

namespace Rtx
{
    class CellStreamer;
    class PictureRenderer;
    class Released;
}

namespace MWRender
{
    class ViewQueue;

    /// Which of the seam's two pictures a view is: `Rtx::ViewRequest::mSubject`'s own word.
    enum class ViewKind
    {
        /// A tile of the world, traced against the scene the renderer holds.
        World,

        /// A subject the game assembled for the picture, mirrored into a scene of its own.
        Subject,
    };

    /// An offscreen view as a ray tracer makes one: the GUI's side of `Rtx::OffscreenTrace`, which names no
    /// GUI and draws the picture itself. This owns the `MyGUI::ITexture` the trace writes into, the copy in
    /// main memory the global map asks for, and the scheduling only the game has: a map tile asked for before
    /// there is a world to draw it against. One class for both kinds of picture, as the trace underneath is
    /// one object either way and a subject's extras are never asked of a tile.
    class TracedView final : public SubjectView
    {
    public:
        /// `context` is the frame thread's, shared by every mirror walk: a subtree both can reach would
        /// otherwise be posed by whichever counter got there first and frozen for the other.
        ///
        /// @param backend what the trace is recorded into.
        /// @param views the list this joins and asks to be drawn on, which outlives it.
        /// @param gui whose texture the trace writes into, and which draws it.
        /// @param identities the renderer's, which a subject's scene takes its identity from.
        TracedView(const OffscreenViewSpec& spec, ViewKind kind, Rtx::PictureRenderer& backend, ViewQueue& views,
            MyGUIRtx::RenderManager& gui, Rtx::WalkContext& context, Rtx::SceneIdentities& identities);
        ~TracedView() override;

        void setView(const osg::Matrixd& view) override { mTrace.setView(view); }
        void setExtent(std::int32_t width, std::int32_t height) override;
        void sceneChanged() override;
        void redraw() override;

        /// The drawing `redraw` asked for: the subject posed at `posing`, walked and handed over, and the
        /// trace recorded. The queue calls it inside the frame's window, once there is a world. Asked for
        /// again while a slot of the subject stands its file and its image is made, as the world stands a
        /// slot again once made: the frame waits on nothing.
        ///
        /// @param posing the renderer's own clock, which advances once per drawn frame whether or not the
        ///        world's does: a doll posed against a stopped clock is frozen at its first drawing. Never stored.
        /// @param releasing what a subject's sweep lets go of goes into (`OffscreenTrace::rebuildSubject`).
        void draw(const Rtx::CellStreamer& ring, const osg::FrameStamp& posing, Rtx::Released& releasing);

        bool isOfWorld() const { return mTrace.isOfWorld(); }

        /// Whether the picture's own scene holds room up, and its hand-over with no picture drawn: what a view not
        /// being drawn owes the arena (`Rtx::Residency::holdsRoom`). The subject is posed and mirrored as a draw
        /// poses it, and what was last traced stays what the interface shows.
        bool holdsRoom() const { return mTrace.holdsRoom(); }
        void handOver(const osg::FrameStamp& posing, Rtx::Released& releasing);

        /// Whether this is a picture of the world taken straight down over `over`: an orthographic world view
        /// whose footprint holds the point. The harness asks it to find a cell's map tile.
        bool coversFromAbove(const osg::Vec2f& over) const;

        /// Whether this picture of the world taken straight down still waits for ground under its box: `ring`
        /// holds a cell there in the band it asked for and has not adopted it. A tile taken before then shows
        /// the cell's objects on nothing, and nothing asks for it again.
        bool waitsForGround(const Rtx::CellStreamer& ring) const;

        /// Gives up the redraw asked for, which the queue will not draw: its scene was left.
        void abandon();

        void keepCopy() override;
        const osg::Image* getCopy() override;
        bool isAbandoned() const override { return mAbandoned; }
        bool pick(float x, float y, osg::NodePath& hit) override { return mTrace.pick(x, y, hit); }
        MyGUI::ITexture& getTexture() const override;

    private:
        /// The ground a picture taken straight down covers, between its two corners.
        struct Footprint
        {
            osg::Vec2f mLow;
            osg::Vec2f mHigh;
        };

        /// The footprint of an orthographic world view, centred under the eye, or nothing for any
        /// other view.
        std::optional<Footprint> footprintFromAbove() const;

        /// Where the copy in main memory stands, for `getCopy`: `OffscreenView::getCopy` promises null until
        /// the copy holds the picture the most recent `redraw()` asked for, since the global map paints the
        /// tile it is handed and marks the cell done, and a black image would stay black for the session.
        enum class CopyState
        {
            /// Nobody asked `keepCopy`, so no trace leaves one.
            NotWanted,

            /// A redraw is asked for and not yet drawn.
            Queued,

            /// The trace that leaves the copy is recorded, and the copy not yet taken.
            Recorded,

            /// `mCopy` holds the picture.
            Taken,
        };

        ViewQueue& mViews;
        Rtx::OffscreenTrace mTrace;

        /// The interface's own texture, taken from the manager under a name of this view's own: its slot in
        /// the renderer's table is what is traced into, and the handle gives both back.
        MyGUIRtx::TextureHandle mTexture;

        osg::ref_ptr<osg::Image> mCopy;
        CopyState mCopyState = CopyState::NotWanted;

        /// Whether the last redraw was given up, which the next one ends.
        bool mAbandoned = false;
    };

}
