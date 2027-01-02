#pragma once

#include <optional>
#include <vector>

#include <glm/vec3.hpp>

#include <components/common/containers/rowindex.hpp>
#include <components/common/containers/slots.hpp>
#include <components/common/locking/mutex.hpp>

namespace Rtx {
/// **Where the game predicts the eye will stand**, a centre a band of cells the streamer stands hidden around: one
/// slot a view the preloader holds (`MWRender::TracedTerrain::createView`), filled as it preloads into the view and
/// emptied as it resets or lets go of it, which is the game's own word that a position is predicted no more. The
/// preload worker writes it and the frame reads it, under its one lock; bounded by the views the preloader holds,
/// of whose centres a target keeps the nearest (`CellTarget::sCentresMost`).
class PredictedBands {
public:
    using Slot = RowIndex<struct PredictedBandRows>;

    /// A slot of no centre, for a view made. Any thread.
    Slot open();

    /// The centre the slot's view was preloaded around. Any thread.
    void place(Slot slot, const glm::vec3& centre);

    /// No centre, for a view reset. Any thread.
    void clear(Slot slot);

    /// The slot back, for a view let go of. Any thread.
    void close(Slot slot);

    /// Appends every centre a slot holds, in the slots' order.
    void collect(std::vector<glm::vec3>& into) const;

private:
    /// `slot`'s centre, an open slot's.
    std::optional<glm::vec3>& centreOf(Slot slot);

    mutable Mutex mMutex{ "predicted bands" };

    /// One a slot ever opened, and the slots no view holds, each of no centre.
    std::vector<std::optional<glm::vec3>> mCentres;
    SlotPool<Slot> mFree;
};
} // namespace Rtx
