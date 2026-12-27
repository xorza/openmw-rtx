#include "viewqueue.hpp"

#include <algorithm>
#include <cstdint>
#include <span>

#include "tracedoverlay.hpp"
#include "tracedview.hpp"
#include "viewschedule.hpp"

namespace MWRender
{
    bool ViewQueue::holdsRoom() const
    {
        return std::ranges::any_of(mRegister.getViews(), [](const TracedView* view) { return view->holdsRoom(); });
    }

    void ViewQueue::handOverHolding(const osg::FrameStamp& posing, Rtx::Released& releasing)
    {
        mRegister.getSchedule().handOverHolding(
            mRegister.getViews(), ViewSchedule<TracedView>::Follows::Nothing, posing, releasing);
    }

    void ViewQueue::draw(const std::uint32_t worldViews, const osg::FrameStamp& posing, const Rtx::CellStreamer& ring,
        Rtx::Released& releasing)
    {
        mRegister.getSchedule().handOverHolding(
            mRegister.getViews(), ViewSchedule<TracedView>::Follows::Flush, posing, releasing);
        mRegister.getSchedule().draw(worldViews, ring, posing, releasing);
    }

    void ViewQueue::leaveScene()
    {
        // A tile still waiting when the player stepped through a door came out of the interior, all clear
        // colour, and the world map painted that cell black. Given up here and not when the queue next
        // reaches it, so a scene left and come back to between two flushes asks for the tile again
        // (`LocalMap::requestMap`). Its paint lets go (`PendingPaints::finish`).
        mRegister.getSchedule().leaveScene();
    }

    TracedView* ViewQueue::findWorldView(const osg::Vec2f& over) const
    {
        const std::span<TracedView* const> views = mRegister.getViews();
        const auto found
            = std::ranges::find_if(views, [&](const TracedView* view) { return view->coversFromAbove(over); });
        return found != views.end() ? *found : nullptr;
    }

    void ViewQueue::finishOverlays()
    {
        for (TracedOverlay* const overlay : mRegister.getOverlays())
            overlay->finish();
    }
}
