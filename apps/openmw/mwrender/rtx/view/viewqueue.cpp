#include "viewqueue.hpp"

#include <algorithm>

#include "tracedoverlay.hpp"
#include "tracedview.hpp"

namespace MWRender
{
    void ViewQueue::adopt(TracedView& view)
    {
        mViews.push_back(&view);
    }

    void ViewQueue::forget(TracedView& view)
    {
        std::erase(mViews, &view);
        mSchedule.forget(view);
    }

    void ViewQueue::redraw(TracedView& view)
    {
        mSchedule.redraw(view);
    }

    bool ViewQueue::holdsRoom() const
    {
        return std::ranges::any_of(mViews, [](const TracedView* view) { return view->holdsRoom(); });
    }

    void ViewQueue::handOverHolding(const osg::FrameStamp& posing, Rtx::Released& releasing)
    {
        mSchedule.handOverHolding(mViews, ViewSchedule<TracedView>::Follows::Nothing, posing, releasing);
    }

    void ViewQueue::draw(const std::uint32_t worldViews, const osg::FrameStamp& posing, const Rtx::CellStreamer& ring,
        Rtx::Released& releasing)
    {
        mSchedule.handOverHolding(mViews, ViewSchedule<TracedView>::Follows::Flush, posing, releasing);
        mSchedule.draw(worldViews, ring, posing, releasing);
    }

    void ViewQueue::leaveScene()
    {
        // A tile still waiting when the player stepped through a door came out of the interior, all clear
        // colour, and the world map painted that cell black. Given up here and not when the queue next
        // reaches it, so a scene left and come back to between two flushes asks for the tile again
        // (`LocalMap::requestMap`). Its paint lets go (`PendingPaints::finish`).
        mSchedule.leaveScene();
    }

    TracedView* ViewQueue::findWorldView(const osg::Vec2f& over) const
    {
        const auto found = std::find_if(
            mViews.begin(), mViews.end(), [&](const TracedView* view) { return view->coversFromAbove(over); });
        return found != mViews.end() ? *found : nullptr;
    }

    void ViewQueue::adoptOverlay(TracedOverlay& overlay)
    {
        mOverlays.push_back(&overlay);
    }

    void ViewQueue::forgetOverlay(TracedOverlay& overlay)
    {
        std::erase(mOverlays, &overlay);
    }

    void ViewQueue::finishOverlays()
    {
        for (TracedOverlay* overlay : mOverlays)
            overlay->finish();
    }
}
