#pragma once

#include <vector>

#include <apps/openmw/mwworld/navmeshplaces.hpp>
#include <apps/rtxtool/model/place.hpp>

namespace RtxTool {
/// A place by the cell it is or is about.
CellAddress addressOf(const MWWorld::NavMeshPlace& place);

/// The places of the content whose tiles are built together, or the one of the cell at `only` where it names one.
std::vector<MWWorld::NavMeshPlace> choosePlaces(const CellAddress& only);
} // namespace RtxTool
