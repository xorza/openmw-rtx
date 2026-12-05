#pragma once

#include <components/detournavigator/objectplacement.hpp>

namespace MWWorld
{
    class CellRef;
    class RefData;

    /// `Placed` only for a reference a content file made that stands in the pose the file gave it
    /// (`docs/architecture.md`, "The game says at the add whether an object stands where the content placed it").
    DetourNavigator::ObjectPlacement getNavigatorPlacement(const CellRef& cellRef, const RefData& refData);
}
