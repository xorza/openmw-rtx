#pragma once

#include <cstdint>
#include <span>
#include <string>
#include <vector>

#include "viewschedule.hpp"

namespace MWRender
{
    class TracedOverlay;
    class TracedView;

    /// The views and overlays that stand, and which views are asked again. **Holds them by pointer and calls none**, so
    /// a view writes itself in here and the queue that calls the views stands over both. Borrowed: the caller owns
    /// every one, and `forget` keeps that sound.
    class ViewRegister
    {
    public:
        /// A name no view of this register has had, for a view's texture: MyGUI keys its textures by
        /// name, so each view names its own.
        std::string nameView() { return "rtx offscreen view " + std::to_string(mNamed++); }

        /// A view made, from its constructor.
        void adopt(TracedView& view) { mViews.push_back(&view); }

        /// Takes a view off every list, because it is going away — the one being drawn included.
        void forget(TracedView& view)
        {
            std::erase(mViews, &view);
            mSchedule.forget(view);
        }

        /// Queues `view` for the next flush. Asked twice in one frame is drawn once.
        void redraw(TracedView& view) { mSchedule.redraw(view); }

        /// An overlay made and going, from its constructor and its destructor.
        void adoptOverlay(TracedOverlay& overlay) { mOverlays.push_back(&overlay); }
        void forgetOverlay(TracedOverlay& overlay) { std::erase(mOverlays, &overlay); }

        /// Every picture alive, in the order made.
        std::span<TracedView* const> getViews() const { return mViews; }

        /// Every overlay alive, in the order made. The game makes one.
        std::span<TracedOverlay* const> getOverlays() const { return mOverlays; }

        /// Which views are asked for and in what order they are drawn.
        ViewSchedule<TracedView>& getSchedule() { return mSchedule; }
        const ViewSchedule<TracedView>& getSchedule() const { return mSchedule; }

    private:
        /// How many views `nameView` has named.
        std::uint32_t mNamed = 0;

        std::vector<TracedView*> mViews;
        std::vector<TracedOverlay*> mOverlays;
        ViewSchedule<TracedView> mSchedule;
    };
}
