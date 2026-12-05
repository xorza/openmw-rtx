#include "navigatorplacement.hpp"

#include <components/esm/position.hpp>

#include "cellref.hpp"
#include "refdata.hpp"

namespace MWWorld
{
    DetourNavigator::ObjectPlacement getNavigatorPlacement(const CellRef& cellRef, const RefData& refData)
    {
        return cellRef.hasContentFile() && cellRef.isPlacedAsMade() && refData.getPosition() == cellRef.getPosition()
            ? DetourNavigator::ObjectPlacement::Placed
            : DetourNavigator::ObjectPlacement::Moved;
    }
}
