#include "navigatorplacement.hpp"

#include <components/esm/position.hpp>

#include "cellref.hpp"
#include "refdata.hpp"

namespace MWWorld {
Nav::ObjectPlacement getNavigatorPlacement(const CellRef& cellRef, const RefData& refData) {
    return cellRef.hasContentFile() && cellRef.isPlacedAsMade() && refData.getPosition() == cellRef.getPosition()
        ? Nav::ObjectPlacement::Placed
        : Nav::ObjectPlacement::Moved;
}
} // namespace MWWorld
