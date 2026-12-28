#pragma once

#include <cstdint>

#include <osg/Vec2f>

#include "viewregister.hpp"

namespace osg
{
    class FrameStamp;
}

namespace Rtx
{
    class CellStreamer;
    class Released;
}

namespace MWRender
{
    class TracedView;

    /// The pictures inside the interface that the ray tracer holds — the views and the map's
    /// overlay — and every call into one: a view asked for since the last frame is drawn in the next frame's
    /// window, after the world's placement and before its trace, where the copy of the tables a
    /// picture reads is the frame's own. Drawn where asked, a picture made a wait of every
    /// placement that could still follow it.
    class ViewQueue
    {
    public:
        /// Where the views and the overlays write themselves in.
        ViewRegister& getRegister() { return mRegister; }

        /// Hands over every view that holds room up and is not about to be drawn, then draws the pictures asked for
        /// since the last flush: every subject's and up to `worldViews` of the world's, the rest waiting for the next.
        /// A fresh load asks for nine map tiles at once and a cell crossing for a row of three; a picture of a subject
        /// is never held back. A picture of the world whose ground `ring` has not stood yet waits for it —
        /// `TracedView::waitsForGround`. A subject is posed at `posing`, and what its sweep lets go of goes into
        /// `releasing` — `TracedView::draw`.
        void draw(std::uint32_t worldViews, const osg::FrameStamp& posing, const Rtx::CellStreamer& ring,
            Rtx::Released& releasing);

        /// Whether a flush is in progress, which a flush inside a flush must not be.
        bool isDrawing() const { return mRegister.getSchedule().isDrawing(); }

        bool hasDeferred() const { return mRegister.getSchedule().hasDeferred(); }

        /// Whether a view alive holds room up (`TracedView::holdsRoom`).
        bool holdsRoom() const;

        /// Hands over every such view, a queued one among them: once on every covered frame, which hands the world over
        /// and draws no view.
        void handOverHolding(const osg::FrameStamp& posing, Rtx::Released& releasing);

        /// The game has left the scene every picture of the world asked so far shows: the last of
        /// its cells unloaded, as a door, a teleport or a load does (`notifyWorldspaceChanged`).
        /// Every such picture still queued is given up (`TracedView::abandon`).
        void leaveScene();

        /// The picture of the world taken straight down over `over`, or null where none is alive:
        /// the local map's tile of the cell the point is in, found by the renderer that drew it.
        TracedView* findWorldView(const osg::Vec2f& over) const;

        /// Finishes every overlay's paints whose pictures have come back: once a frame, after the
        /// frame behind was collected, which is what brought them.
        void finishOverlays();

    private:
        ViewRegister mRegister;
    };
}
