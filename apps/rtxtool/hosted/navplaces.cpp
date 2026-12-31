#include "navplaces.hpp"

#include <variant>

#include <apps/openmw/mwbase/environment.hpp>
#include <apps/openmw/mwbase/world.hpp>
#include <apps/openmw/mwworld/esmstore.hpp>
#include <components/esm3/loadcell.hpp>

namespace RtxTool {
namespace {
CellAddress addressOf(const MWWorld::NavMeshPlace& place) {
    if (const auto* const exterior = std::get_if<MWWorld::ExteriorPlace>(&place)) {
        return CellAddress::exterior(exterior->mCell.x(), exterior->mCell.y());
    }
    return CellAddress::interior(std::get<MWWorld::InteriorPlace>(place).mCell->mName);
}
} // namespace

std::vector<MWWorld::NavMeshPlace> choosePlaces(const CellAddress& only) {
    std::vector<MWWorld::NavMeshPlace> places
        = MWWorld::collectNavMeshPlaces(MWBase::Environment::get().getWorld()->getStore());
    if (!only.empty()) {
        std::erase_if(places, [&](const MWWorld::NavMeshPlace& place) { return addressOf(place) != only; });
    }
    return places;
}
} // namespace RtxTool
