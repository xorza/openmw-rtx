#include "navmeshplaces.hpp"

#include <cstdint>
#include <set>
#include <utility>

#include <glm/vec2.hpp>

#include <components/esm3/loadcell.hpp>
#include <components/esm3/loadland.hpp>
#include <components/measures/constants.hpp>
#include <components/nav/tile/settingsutils.hpp>
#include <components/nav/tile/tilebounds.hpp>

#include "esmstore.hpp"
#include "store.hpp"

namespace MWWorld {
std::vector<NavMeshPlace> collectNavMeshPlaces(const ESMStore& store) {
    std::vector<NavMeshPlace> places;
    const Store<ESM::Cell>& cells = store.get<ESM::Cell>();
    for (auto cell = cells.intBegin(); cell != cells.intEnd(); ++cell) {
        places.emplace_back(InteriorPlace{ .mCell = &*cell });
    }

    std::set<std::pair<std::int32_t, std::int32_t>> outdoors;
    const auto addWithNeighbours = [&](const std::int32_t atX, const std::int32_t atY) {
        for (std::int32_t x = atX - 1; x <= atX + 1; ++x) {
            for (std::int32_t y = atY - 1; y <= atY + 1; ++y) {
                outdoors.emplace(x, y);
            }
        }
    };
    for (auto cell = cells.extBegin(); cell != cells.extEnd(); ++cell) {
        addWithNeighbours(cell->getGridX(), cell->getGridY());
    }
    for (const ESM::Land& land : store.get<ESM::Land>()) {
        addWithNeighbours(land.mX, land.mY);
    }
    for (const auto& [x, y] : outdoors) {
        places.emplace_back(ExteriorPlace{ .mCell = osg::Vec2i(x, y) });
    }
    return places;
}

Nav::TileRange getTilesCentredIn(const osg::Vec2i& cell, const Nav::BuildSettings& settings) {
    const auto getCorner = [](const osg::Vec2i& at) {
        return glm::vec2(static_cast<float>(at.x()), static_cast<float>(at.y()))
            * static_cast<float>(Constants::CellSizeInUnits);
    };
    return Nav::getTilesCentredIn(
        settings, Nav::TileBounds{ .mMin = getCorner(cell), .mMax = getCorner(cell + osg::Vec2i(1, 1)) }
    );
}
} // namespace MWWorld
