#pragma once

#include <components/detournavigator/objectplacement.hpp>

namespace MWWorld
{
    class CellRef;
    class RefData;

    /// `Placed` only for a reference a content file made that keeps the pose and scale the file gave it
    /// (`MWWorld::CellRef::isPlacedAsMade`) and stands in that pose (`docs/architecture.md`, "The game says at the
    /// add whether an object stands where the content placed it").
    DetourNavigator::ObjectPlacement getNavigatorPlacement(const CellRef& cellRef, const RefData& refData);
}
