#include "cellhold.hpp"

#include <cassert>

#include "cellstore.hpp"
#include "containerstore.hpp" // IWYU pragma: keep: the store whole, which a Ptr hands out
#include "ptr.hpp"

namespace MWWorld {
CellHold::CellHold(const CellStore& cell) {
    take(cell);
}

CellHold::CellHold(const ConstPtr& object) {
    if (object.mCell != nullptr) {
        take(*object.mCell);
    } else if (object.mContainerStore != nullptr) {
        if (const Ptr& holder = object.mContainerStore->getPtr(); holder.mCell != nullptr) {
            take(*holder.mCell);
        }
    }
}

CellHold::~CellHold() {
    if (mCell != nullptr) {
        assert(mCell->mHolds > 0);
        --mCell->mHolds;
    }
}

void CellHold::take(const CellStore& cell) {
    static_cast<void>(cell.loaded());
    ++cell.mHolds;
    mCell = &cell;
}
} // namespace MWWorld
