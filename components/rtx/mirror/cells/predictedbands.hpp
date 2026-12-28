#pragma once

#include <mutex>
#include <optional>
#include <vector>

#include <osg/Vec3f>

#include <components/rtx/common/index.hpp>
#include <components/rtx/containers/slots.hpp>

namespace Rtx
{
    /// **Where the game predicts the eye will stand**, a centre a band of cells the streamer stands hidden around: one
    /// slot a view the preloader holds (`MWRender::TracedTerrain::createView`), filled as it preloads into the view and
    /// emptied as it resets or lets go of it, which is the game's own word that a position is predicted no more. The
    /// preload worker writes it and the frame reads it, under its one lock; bounded by the views the preloader holds,
    /// of whose centres a target keeps the nearest (`CellTarget::sCentresMost`).
    class PredictedBands
    {
    public:
        using Slot = RowIndex<struct PredictedBandRows>;

        /// A slot of no centre, for a view made. Any thread.
        Slot open();

        /// The centre the slot's view was preloaded around. Any thread.
        void place(Slot slot, const osg::Vec3f& centre);

        /// No centre, for a view reset. Any thread.
        void clear(Slot slot);

        /// The slot back, for a view let go of. Any thread.
        void close(Slot slot);

        /// Appends every centre a slot holds, in the slots' order.
        void collect(std::vector<osg::Vec3f>& into) const;

    private:
        /// `slot`'s centre, an open slot's.
        std::optional<osg::Vec3f>& centreOf(Slot slot);

        mutable std::mutex mMutex;

        /// One a slot ever opened, and the slots no view holds, each of no centre.
        std::vector<std::optional<osg::Vec3f>> mCentres;
        SlotPool<Slot> mFree;
    };
}
